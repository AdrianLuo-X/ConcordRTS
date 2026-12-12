#include "ui/resources/RuntimeMenuResourceWatch.h"
#include "runtime/config/RuntimeConfig.h"

#include <array>
#include <cstdint>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
namespace fs = std::filesystem;

fs::path absolutePath(const fs::path& path) {
    std::error_code error;
    const fs::path absolute = fs::absolute(path, error);
#ifdef __linux__
    if (error) return path;
    fs::path normalized = absolute.lexically_normal();
    if (normalized.has_relative_path() && normalized.filename().empty()) {
        // A trailing separator does not identify a different directory.
        normalized = normalized.parent_path();
    }
    return normalized;
#else
    return error ? path : absolute.lexically_normal();
#endif
}

RuntimeMenuResourcePaths configPaths(const RuntimeConfig& config) {
    // Reuse RuntimeConfig's resolved roots; do not rediscover or reorder them.
    // Like RuntimeConfigPaths, this compatibility input is ACP on Windows.
    return {fs::path(config.resourceRootPath), fs::path(config.localDataRootPath)};
}

struct FileStamp {
    fs::file_time_type modified{};
    std::uintmax_t size = 0;
    bool operator==(const FileStamp&) const = default;
};

FileStamp stamp(const fs::path& path) {
    std::error_code error;
    FileStamp result;
    result.modified = fs::last_write_time(path, error);
    if (!error) result.size = fs::file_size(path, error);
    return result;
}

constexpr std::array<const char*, 4> localInputs{
    "rulesmd.ini", "mpmodesmd.ini", "coopcampmd.ini", "soundmd.ini"
};

#ifdef __linux__
class UniqueFd {
public:
    explicit UniqueFd(int fd = -1) noexcept : fd_(fd) {}
    ~UniqueFd() { reset(); }
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    int get() const noexcept { return fd_; }
    void reset(int fd = -1) noexcept {
        if (fd_ >= 0) ::close(fd_);
        fd_ = fd;
    }

private:
    int fd_;
};

struct DirectoryIdentity {
    dev_t device{};
    ino_t inode{};
    bool operator==(const DirectoryIdentity&) const = default;
};

class LinuxMenuTreeWatch {
public:
    void arm(const fs::path& resourceRoot, const fs::path& exportRoot) {
        roots_[0].path = resourceRoot;
        roots_[1].path = exportRoot;
        events_.reset(::inotify_init1(IN_NONBLOCK | IN_CLOEXEC));
        if (events_.get() < 0) return;
        for (auto& root : roots_) {
            if (!watchTree(root)) {
                events_.reset();
                return;
            }
        }
    }

    bool unchanged() const noexcept {
        if (events_.get() < 0) return false;
        for (const auto& root : roots_) {
            struct stat current{};
            if (::lstat(root.path.c_str(), &current) != 0
                || !S_ISDIR(current.st_mode)
                || DirectoryIdentity{current.st_dev, current.st_ino} != root.identity) {
                return false;
            }
        }
        // Leave every event queued so this menu generation stays stale.
        struct pollfd state{events_.get(), POLLIN, 0};
        return ::poll(&state, 1, 0) == 0;
    }

private:
    struct Root {
        fs::path path;
        DirectoryIdentity identity;
    };

    bool watchTree(Root& root) {
        const UniqueFd directory(::open(
            root.path.c_str(), O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC
        ));
        struct stat info{};
        if (directory.get() < 0 || ::fstat(directory.get(), &info) != 0
            || !S_ISDIR(info.st_mode)) return false;
        root.identity = {info.st_dev, info.st_ino};

        // Anchor the root watch and traversal on the same directory inode.
        const fs::path anchored = fs::path("/proc/self/fd")
            / std::to_string(directory.get());
        constexpr std::uint32_t treeEvents = IN_ONLYDIR | IN_CREATE | IN_DELETE
            | IN_MOVED_FROM | IN_MOVED_TO | IN_MOVE_SELF | IN_DELETE_SELF
            | IN_MODIFY | IN_CLOSE_WRITE | IN_ATTRIB;
        if (::inotify_add_watch(events_.get(), anchored.c_str(), treeEvents) < 0) return false;

        std::error_code error;
        const fs::recursive_directory_iterator end;
        for (fs::recursive_directory_iterator it(anchored, error);
             !error && it != end; it.increment(error)) {
            const fs::path& path = it->path();
            if (::lstat(path.c_str(), &info) != 0) return false;
            if (S_ISDIR(info.st_mode)) {
                if (::inotify_add_watch(events_.get(), path.c_str(),
                        treeEvents | IN_DONT_FOLLOW) < 0) return false;
            } else if (!S_ISREG(info.st_mode) || info.st_nlink != 1) {
                // An alias can change through a path outside the watched tree.
                return false;
            }
        }
        return !error;
    }

    UniqueFd events_;
    std::array<Root, 2> roots_{};
};
#endif
} // namespace

struct RuntimeMenuResourceWatch::Impl {
    fs::path resourceRoot;
    fs::path localRoot;
    std::array<FileStamp, localInputs.size()> localStamps{};
#ifdef _WIN32
    std::array<HANDLE, 2> handles{INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE};
#elif defined(__linux__)
    LinuxMenuTreeWatch notifications;
#endif

    explicit Impl(const RuntimeMenuResourcePaths& paths)
        : resourceRoot(absolutePath(paths.resourceRoot)),
          localRoot(absolutePath(paths.localDataRoot)) {
#ifdef _WIN32
        const std::array<fs::path, 2> roots{
            resourceRoot, localRoot / "resources" / "mix_exports"
        };
        for (std::size_t i = 0; i < roots.size(); ++i) {
            handles[i] = FindFirstChangeNotificationW(
                roots[i].c_str(), TRUE,
                FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME
                    | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
        }
#elif defined(__linux__)
        notifications.arm(resourceRoot, localRoot / "resources" / "mix_exports");
#endif
        for (std::size_t i = 0; i < localInputs.size(); ++i) {
            localStamps[i] = stamp(localRoot / localInputs[i]);
        }
    }

    ~Impl() {
#ifdef _WIN32
        for (HANDLE handle : handles) {
            if (handle != INVALID_HANDLE_VALUE) FindCloseChangeNotification(handle);
        }
#endif
    }

    bool sameRoots(const RuntimeMenuResourcePaths& paths) const {
        return resourceRoot == absolutePath(paths.resourceRoot)
            && localRoot == absolutePath(paths.localDataRoot);
    }

    bool unchanged(const RuntimeMenuResourcePaths& paths) const {
        if (!sameRoots(paths)) return false;
#ifdef _WIN32
        for (HANDLE handle : handles) {
            if (handle == INVALID_HANDLE_VALUE
                || WaitForSingleObject(handle, 0) != WAIT_TIMEOUT) return false;
        }
#elif defined(__linux__)
        if (!notifications.unchanged()) return false;
#else
        // No notification backend exists here yet. Do not certify a stale tree.
        return false;
#endif
        for (std::size_t i = 0; i < localInputs.size(); ++i) {
            if (stamp(localRoot / localInputs[i]) != localStamps[i]) return false;
        }
        return true;
    }
};

RuntimeMenuResourceWatch::RuntimeMenuResourceWatch(const RuntimeConfig& config)
    : RuntimeMenuResourceWatch(configPaths(config)) {}
RuntimeMenuResourceWatch::RuntimeMenuResourceWatch(const RuntimeMenuResourcePaths& paths)
    : impl_(std::make_unique<Impl>(paths)) {}
RuntimeMenuResourceWatch::~RuntimeMenuResourceWatch() = default;
bool RuntimeMenuResourceWatch::sameRoots(const RuntimeConfig& config) const {
    return sameRoots(configPaths(config));
}
bool RuntimeMenuResourceWatch::sameRoots(const RuntimeMenuResourcePaths& paths) const {
    return impl_->sameRoots(paths);
}
bool RuntimeMenuResourceWatch::unchanged(const RuntimeConfig& config) const {
    return unchanged(configPaths(config));
}
bool RuntimeMenuResourceWatch::unchanged(const RuntimeMenuResourcePaths& paths) const {
    return impl_->unchanged(paths);
}
