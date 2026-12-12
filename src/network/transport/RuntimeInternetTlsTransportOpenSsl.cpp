#include "network/transport/RuntimeInternetTlsTransport.h"
#include "network/transport/private/RuntimeInternetTlsCertificateOpenSsl.h"

#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <limits>
#include <map>
#include <system_error>
#include <utility>

namespace {

constexpr std::size_t recordBytes = 16U * 1024U;
constexpr std::size_t transportBufferBytes = 64U * 1024U;

using TlsState = RuntimeInternetTlsState;
using StreamStatus = RuntimeInternetTcpStreamIoStatus;
using StreamResult = RuntimeInternetTcpStreamIoResult;
using StreamIdentity = RuntimeInternetAuthenticatedTcpStreamIdentity;
using TlsPtr = std::unique_ptr<SSL, decltype(&SSL_free)>;
using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free)>;

class Socket {
public:
    explicit Socket(int fd = -1) noexcept : fd_(fd) {}
    ~Socket() { reset(); }
    Socket(Socket&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) {
            reset();
            fd_ = std::exchange(other.fd_, -1);
        }
        return *this;
    }
    explicit operator bool() const noexcept { return fd_ >= 0; }
    int get() const noexcept { return fd_; }
    void reset() noexcept {
        if (*this) (void)::close(std::exchange(fd_, -1));
    }

private:
    int fd_;
};

std::string socketError(const char* operation, int code) {
    return std::string(operation) + ": "
        + std::error_code(code, std::generic_category()).message();
}

std::string sslError(const char* operation, int kind, int sysError) {
    if (const char* reason = ERR_reason_error_string(ERR_peek_last_error())) {
        return std::string(operation) + ": " + reason;
    }
    if (kind == SSL_ERROR_SYSCALL && sysError != 0) {
        return socketError(operation, sysError);
    }
    return std::string(operation) + ": TLS connection closed without a complete operation";
}

bool retrySocket(int code) noexcept {
    return code == EAGAIN || code == EWOULDBLOCK || code == EINTR;
}

bool retryTls(int kind) noexcept {
    return kind == SSL_ERROR_WANT_READ || kind == SSL_ERROR_WANT_WRITE;
}

bool validLimits(const RuntimeInternetTlsLimits& limits) {
    return limits.connectTimeoutMilliseconds != 0
        && limits.handshakeTimeoutMilliseconds != 0;
}

bool validIdentity(const StreamIdentity& identity) {
    return !identity.authenticatedServiceId.empty()
        && !identity.authenticatedPeerId.empty();
}

std::uint64_t deadline(std::uint64_t now, std::uint32_t timeout) {
    return now + std::min<std::uint64_t>(
        timeout, std::numeric_limits<std::uint64_t>::max() - now);
}

void setTcpNoDelay(int fd) noexcept {
    const int enabled = 1;
    (void)::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled));
}

Socket connectSocket(const RuntimeInternetEndpoint& endpoint, bool& connected,
                     std::string& error) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* resolved = nullptr;
    const std::string port = std::to_string(endpoint.port);
    if (::getaddrinfo(endpoint.address.c_str(), port.c_str(), &hints, &resolved) != 0) {
        error = "could not resolve TLS endpoint";
        return Socket{};
    }
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> addresses(
        resolved, freeaddrinfo);
    int lastError = EADDRNOTAVAIL;
    for (auto* address = addresses.get(); address; address = address->ai_next) {
        Socket fd(::socket(address->ai_family,
            address->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC, address->ai_protocol));
        if (!fd) {
            lastError = errno;
            continue;
        }
        setTcpNoDelay(fd.get());
        const int result = ::connect(fd.get(), address->ai_addr, address->ai_addrlen);
        connected = result == 0;
        if (connected || errno == EINPROGRESS || errno == EINTR) return fd;
        lastError = errno;
    }
    error = socketError("connecting TLS socket", lastError);
    return Socket{};
}

Socket listenSocket(const RuntimeInternetTlsServerConfig& config,
                    std::uint16_t& port, std::string& error) {
    Socket fd(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP));
    if (!fd) {
        error = socketError("opening TLS listener", errno);
        return Socket{};
    }
    const int enabled = 1;
    if (::setsockopt(fd.get(), SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled)) != 0) {
        error = socketError("configuring TLS listener", errno);
        return Socket{};
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(config.port);
    address.sin_addr.s_addr = htonl(config.bindScope == RuntimeInternetTlsBindScope::LoopbackIpv4
        ? INADDR_LOOPBACK : INADDR_ANY);
    if (::bind(fd.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0
        || ::listen(fd.get(), static_cast<int>(config.maximumConnections)) != 0) {
        error = socketError("binding TLS listener", errno);
        return Socket{};
    }
    socklen_t length = sizeof(address);
    if (::getsockname(fd.get(), reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        error = socketError("reading TLS listener port", errno);
        return Socket{};
    }
    port = ntohs(address.sin_port);
    return fd;
}

bool configureClient(SSL_CTX* context, const RuntimeInternetTlsClientConfig& config,
                     std::string& error) {
    SSL_CTX_set_verify(context, SSL_VERIFY_PEER, nullptr);
    auto* trust = RuntimeInternetTlsCertificateInterop::nativePeerTrust(config.peerTrust);
    const int configured = trust ? SSL_CTX_set1_verify_cert_store(context, trust)
        : SSL_CTX_set_default_verify_paths(context);
    if (configured != 1) {
        error = "could not load TLS certificate trust";
        return false;
    }
    if (config.checkCertificateRevocation
        && X509_VERIFY_PARAM_set_flags(SSL_CTX_get0_param(context),
               X509_V_FLAG_CRL_CHECK | X509_V_FLAG_CRL_CHECK_ALL) != 1) {
        error = "could not configure TLS certificate revocation checks";
        return false;
    }
    return true;
}

bool configurePeerName(SSL* tls, const std::string& name) {
    SSL_set_hostflags(tls, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
    in_addr ipv4{};
    in6_addr ipv6{};
    if (::inet_pton(AF_INET, name.c_str(), &ipv4) == 1
        || ::inet_pton(AF_INET6, name.c_str(), &ipv6) == 1) {
        return X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(tls), name.c_str()) == 1;
    }
    return SSL_set1_host(tls, name.c_str()) == 1
        && SSL_set_tlsext_host_name(tls, name.c_str()) == 1;
}

bool verifyPeer(SSL* tls, const std::optional<RuntimeInternetTlsSha256>& expectedPin,
                std::string& error) {
    const auto verified = SSL_get_verify_result(tls);
    if (verified != X509_V_OK) {
        error = std::string("TLS certificate verification failed: ")
            + X509_verify_cert_error_string(verified);
        return false;
    }
    const auto* leaf = SSL_get0_peer_certificate(tls);
    if (!leaf) {
        error = "TLS peer did not provide a server certificate";
        return false;
    }
    if (expectedPin) {
        RuntimeInternetTlsSha256 pin{};
        unsigned int length = 0;
        if (X509_digest(leaf, EVP_sha256(), pin.data(), &length) != 1
            || length != pin.size()
            || CRYPTO_memcmp(pin.data(), expectedPin->data(), pin.size()) != 0) {
            error = "TLS leaf certificate SHA-256 pin did not match";
            return false;
        }
    }
    return true;
}

// The BIO pair keeps TLS processing and socket backpressure separate. Both
// directions are bounded and use the same nonblocking descriptor.
class Connection {
public:
    explicit Connection(Socket socket) noexcept : socket_(std::move(socket)) {}
    ~Connection() { close(); }

    bool bind(SSL_CTX* context, bool server) {
        ERR_clear_error();
        tls_.reset(SSL_new(context));
        BIO* sslSide = nullptr;
        BIO* socketSide = nullptr;
        const int paired = tls_ ? BIO_new_bio_pair(
            &sslSide, transportBufferBytes, &socketSide, transportBufferBytes) : 0;
        BioPtr sslBio(sslSide, BIO_free);
        wire_.reset(socketSide);
        if (paired != 1) return fail("could not initialize nonblocking TLS buffers");
        SSL_set_bio(tls_.get(), sslBio.get(), sslBio.get());
        (void)sslBio.release();
        if (server) SSL_set_accept_state(tls_.get());
        else SSL_set_connect_state(tls_.get());
        return true;
    }

    SSL* ssl() const noexcept { return tls_.get(); }
    int fd() const noexcept { return socket_.get(); }
    TlsState state = TlsState::Idle;
    std::string error;

    bool fail(std::string problem) {
        error = std::move(problem);
        state = TlsState::Failed;
        socket_.reset();
        return false;
    }

    void startHandshake(std::uint64_t now, std::uint32_t timeout) {
        state = TlsState::Handshaking;
        handshakeDeadline_ = deadline(now, timeout);
    }

    bool advanceHandshake(std::uint64_t now, bool& progressed,
                          const RuntimeInternetTlsClientConfig* client = nullptr) {
        if (now >= handshakeDeadline_) return fail("TLS handshake timed out");
        if (!pump(progressed)) return false;
        if (!handshakeCompleted_) {
            ERR_clear_error();
            errno = 0;
            const int result = SSL_do_handshake(tls_.get());
            const int sysError = errno;
            if (result != 1) {
                const int kind = SSL_get_error(tls_.get(), result);
                if (retryTls(kind)) return flush(progressed);
                auto message = sslError("TLS handshake failed", kind, sysError);
                if (client) {
                    const auto verified = SSL_get_verify_result(tls_.get());
                    if (verified != X509_V_OK) {
                        message = std::string("TLS certificate verification failed: ")
                            + X509_verify_cert_error_string(verified);
                    }
                }
                (void)sendCiphertext();
                return fail(std::move(message));
            }
            if (client && !verifyPeer(tls_.get(), client->leafCertificateSha256, error)) {
                return fail(std::move(error));
            }
            handshakeCompleted_ = true;
            progressed = true;
        }
        if (!flush(progressed)) return false;
        if (BIO_ctrl_pending(wire_.get()) == 0) state = TlsState::Open;
        return true;
    }

    bool peerGoneBeforeHandoff() const noexcept {
        if (SSL_has_pending(tls_.get())
            || BIO_ctrl_get_write_guarantee(wire_.get()) != transportBufferBytes) {
            return false;
        }
        char byte = 0;
        const auto result = ::recv(fd(), &byte, 1U, MSG_PEEK);
        return result == 0 || (result < 0 && !retrySocket(errno));
    }

    StreamResult read(std::span<std::uint8_t> destination) {
        if (state != TlsState::Open) return terminal();
        if (destination.empty()) return {StreamStatus::Progress, 0, {}};
        bool progressed = false;
        if (!pump(progressed) || !driveWrite(progressed)) return terminal();
        if (pendingWrite_) return {StreamStatus::WouldBlock, 0, {}};
        std::size_t readBytes = 0;
        ERR_clear_error();
        errno = 0;
        const int result = SSL_read_ex(tls_.get(), destination.data(),
            std::min(destination.size(), recordBytes), &readBytes);
        const int sysError = errno;
        if (result == 1) {
            if (!flush(progressed)) return {StreamStatus::Failed, readBytes, error};
            return {StreamStatus::Progress, readBytes, {}};
        }
        const int kind = SSL_get_error(tls_.get(), result);
        if (retryTls(kind)) {
            if (!flush(progressed)) return terminal();
            return {StreamStatus::WouldBlock, 0, {}};
        }
        handleIoEnd("reading TLS stream", kind, sysError);
        return terminal();
    }

    StreamResult write(std::span<const std::uint8_t> source) {
        if (state != TlsState::Open) return terminal();
        if (source.empty()) return {StreamStatus::Progress, 0, {}};
        bool progressed = false;
        if (!pump(progressed) || !driveWrite(progressed)) return terminal();
        if (pendingWrite_ || BIO_ctrl_pending(wire_.get()) != 0) {
            return {StreamStatus::WouldBlock, 0, {}};
        }
        const auto accepted = std::min(source.size(), pending_.size());
        std::copy_n(source.data(), accepted, pending_.data());
        pendingWrite_ = accepted;
        if (!driveWrite(progressed)) return terminal();
        return {StreamStatus::Progress, accepted, {}};
    }

    void close() noexcept {
        if (socket_ && tls_ && state == TlsState::Open && pendingWrite_ == 0) {
            ERR_clear_error();
            (void)SSL_shutdown(tls_.get());
            for (int i = 0; i < 4 && sendCiphertext() > 0; ++i) {}
        }
        socket_.reset();
        if (pendingWrite_) OPENSSL_cleanse(pending_.data(), pendingWrite_);
        pendingWrite_ = 0;
        state = TlsState::Closed;
    }

private:
    int sendCiphertext() noexcept {
        char* data = nullptr;
        const int available = BIO_nread0(wire_.get(), &data);
        if (available <= 0) return 0;
        const auto sent = ::send(fd(), data, static_cast<std::size_t>(available), MSG_NOSIGNAL);
        if (sent < 0) return retrySocket(errno) ? 0 : -errno;
        if (sent == 0) return -EPIPE;
        const int consumed = BIO_nread(wire_.get(), &data, static_cast<int>(sent));
        return consumed == sent ? consumed : -EIO;
    }

    bool flush(bool& progressed) {
        const int sent = sendCiphertext();
        if (sent < 0) return fail(socketError("writing TLS socket", -sent));
        if (sent > 0) progressed = true;
        return true;
    }

    bool pump(bool& progressed) {
        if (!flush(progressed)) return false;
        if (socketEof_) return true;
        char* data = nullptr;
        const int available = BIO_nwrite0(wire_.get(), &data);
        if (available <= 0) return true;
        const auto received = ::recv(fd(), data, static_cast<std::size_t>(available), 0);
        if (received < 0) {
            const int code = errno;
            return retrySocket(code) || fail(socketError("reading TLS socket", code));
        }
        if (received == 0) {
            socketEof_ = true;
            if (BIO_shutdown_wr(wire_.get()) != 1) {
                return fail("could not signal TCP EOF to TLS");
            }
        } else if (BIO_nwrite(wire_.get(), &data, static_cast<int>(received)) != received) {
            return fail("could not buffer incoming TLS data");
        }
        progressed = true;
        return true;
    }

    bool driveWrite(bool& progressed) {
        if (!pendingWrite_) return true;
        std::size_t written = 0;
        ERR_clear_error();
        errno = 0;
        const int result = SSL_write_ex(tls_.get(), pending_.data(), pendingWrite_, &written);
        const int sysError = errno;
        if (result != 1) {
            const int kind = SSL_get_error(tls_.get(), result);
            if (retryTls(kind)) return flush(progressed);
            handleIoEnd("writing TLS stream", kind, sysError);
            return false;
        }
        if (written != pendingWrite_) return fail("TLS write did not consume its complete record");
        OPENSSL_cleanse(pending_.data(), pendingWrite_);
        pendingWrite_ = 0;
        return flush(progressed);
    }

    void handleIoEnd(const char* operation, int kind, int sysError) {
        if (kind == SSL_ERROR_ZERO_RETURN
            && (SSL_get_shutdown(tls_.get()) & SSL_RECEIVED_SHUTDOWN) != 0) {
            close();
        } else {
            (void)fail(sslError(operation, kind, sysError));
        }
    }

    StreamResult terminal() const {
        if (state == TlsState::Closed) return {StreamStatus::Closed, 0, {}};
        return {StreamStatus::Failed, 0, error.empty() ? "TLS stream is not open" : error};
    }

    Socket socket_;
    TlsPtr tls_{nullptr, SSL_free};
    BioPtr wire_{nullptr, BIO_free};
    std::uint64_t handshakeDeadline_ = 0;
    bool handshakeCompleted_ = false;
    bool socketEof_ = false;
    std::array<std::uint8_t, recordBytes> pending_{};
    std::size_t pendingWrite_ = 0;
};

class AuthenticatedStream final : public RuntimeInternetAuthenticatedTcpStream {
public:
    AuthenticatedStream(std::unique_ptr<Connection> connection, StreamIdentity identity)
        : connection_(std::move(connection)), identity_(std::move(identity)) {}
    const StreamIdentity& identity() const override { return identity_; }
    StreamResult read(std::span<std::uint8_t> destination) override {
        return connection_->read(destination);
    }
    StreamResult write(std::span<const std::uint8_t> source) override {
        return connection_->write(source);
    }
    void close() noexcept override { connection_->close(); }

private:
    std::unique_ptr<Connection> connection_;
    StreamIdentity identity_;
};

} // namespace

RuntimeInternetTlsOpenSslContext makeRuntimeInternetTlsOpenSslContext(
    bool server, std::string& errorMessage
) {
    ERR_clear_error();
    RuntimeInternetTlsOpenSslContext context(
        SSL_CTX_new(server ? TLS_server_method() : TLS_client_method()), SSL_CTX_free);
    if (!context || SSL_CTX_set_min_proto_version(context.get(), TLS1_2_VERSION) != 1) {
        errorMessage = sslError("could not configure TLS 1.2 or newer", SSL_ERROR_SSL, 0);
        return {nullptr, SSL_CTX_free};
    }
    SSL_CTX_set_options(context.get(), SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_max_cert_list(context.get(), 512U * 1024U);
    return context;
}

struct RuntimeInternetTlsClient::Impl {
    std::unique_ptr<Connection> connection;
    RuntimeInternetTlsClientConfig config;
    StreamIdentity identity;
    TlsState emptyState = TlsState::Idle;
    std::string error;
    std::uint64_t connectDeadline = 0;
};

RuntimeInternetTlsClient::RuntimeInternetTlsClient() : impl_(std::make_unique<Impl>()) {}
RuntimeInternetTlsClient::~RuntimeInternetTlsClient() = default;
RuntimeInternetTlsClient::RuntimeInternetTlsClient(RuntimeInternetTlsClient&&) noexcept = default;
RuntimeInternetTlsClient& RuntimeInternetTlsClient::operator=(RuntimeInternetTlsClient&&) noexcept = default;

bool RuntimeInternetTlsClient::begin(
    RuntimeInternetTlsClientConfig config, StreamIdentity identity, std::uint64_t now,
    std::string& error
) {
    impl_ = std::make_unique<Impl>();
    error.clear();
    const auto failed = [&](std::string message) {
        error = std::move(message);
        impl_->emptyState = TlsState::Failed;
        impl_->error = error;
        return false;
    };
    if (config.endpoint.address.empty() || config.endpoint.port == 0
        || config.endpoint.address.find('\0') != std::string::npos
        || config.serverName.empty() || config.serverName.size() > 253
        || config.serverName.find('\0') != std::string::npos
        || !validLimits(config.limits) || !validIdentity(identity)) {
        return failed("TLS client configuration is incomplete");
    }
    auto context = makeRuntimeInternetTlsOpenSslContext(false, error);
    if (!context || !configureClient(context.get(), config, error)) return failed(error);
    bool connected = false;
    auto socket = connectSocket(config.endpoint, connected, error);
    if (!socket) return failed(error);
    auto connection = std::make_unique<Connection>(std::move(socket));
    if (!connection->bind(context.get(), false)) return failed(connection->error);
    if (!configurePeerName(connection->ssl(), config.serverName)) {
        return failed("TLS peer name could not be configured");
    }
    if (connected) connection->startHandshake(now, config.limits.handshakeTimeoutMilliseconds);
    else connection->state = TlsState::TcpConnecting;
    impl_->config = std::move(config);
    impl_->identity = std::move(identity);
    impl_->connectDeadline = deadline(now, impl_->config.limits.connectTimeoutMilliseconds);
    impl_->connection = std::move(connection);
    return true;
}

RuntimeInternetTlsPollResult RuntimeInternetTlsClient::poll(std::uint64_t now) {
    if (!impl_) return {TlsState::Closed, false, {}};
    if (!impl_->connection) return {impl_->emptyState, false, impl_->error};
    auto& connection = *impl_->connection;
    bool progressed = false;
    if (connection.state == TlsState::TcpConnecting) {
        if (now >= impl_->connectDeadline) {
            (void)connection.fail("TLS TCP connection timed out");
        } else {
            pollfd interest{connection.fd(), POLLOUT, 0};
            const int ready = ::poll(&interest, 1U, 0);
            if (ready < 0 && errno != EINTR) {
                (void)connection.fail(socketError("polling TLS connection", errno));
            } else if (ready > 0) {
                int code = 0;
                socklen_t length = sizeof(code);
                if (::getsockopt(connection.fd(), SOL_SOCKET, SO_ERROR, &code, &length) != 0) {
                    code = errno;
                }
                if (code != 0) {
                    (void)connection.fail(socketError("completing TLS connection", code));
                } else {
                    connection.startHandshake(now, impl_->config.limits.handshakeTimeoutMilliseconds);
                    progressed = true;
                }
            }
        }
    }
    if (connection.state == TlsState::Handshaking) {
        (void)connection.advanceHandshake(now, progressed, &impl_->config);
    }
    return {connection.state, progressed, connection.error};
}

std::unique_ptr<RuntimeInternetAuthenticatedTcpStream> RuntimeInternetTlsClient::takeStream(
    std::string& error
) {
    error.clear();
    if (!impl_ || !impl_->connection || impl_->connection->state != TlsState::Open) {
        error = "TLS client stream is not ready";
        return {};
    }
    auto stream = std::make_unique<AuthenticatedStream>(
        std::move(impl_->connection), std::move(impl_->identity));
    impl_->emptyState = TlsState::Closed;
    return stream;
}

RuntimeInternetTlsState RuntimeInternetTlsClient::state() const {
    if (!impl_) return TlsState::Closed;
    return impl_->connection ? impl_->connection->state : impl_->emptyState;
}

void RuntimeInternetTlsClient::close() noexcept { impl_.reset(); }

struct RuntimeInternetTlsServer::Impl {
    struct Peer {
        std::unique_ptr<Connection> connection;
        std::string address;
        bool announced = false;
    };

    Socket listener;
    RuntimeInternetTlsOpenSslContext context{nullptr, SSL_CTX_free};
    RuntimeInternetTlsLimits limits;
    std::uint16_t port = 0;
    std::size_t maximumConnections = 0;
    std::uint64_t nextId = 1;
    std::map<std::uint64_t, Peer> peers;
};

RuntimeInternetTlsServer::RuntimeInternetTlsServer() = default;
RuntimeInternetTlsServer::~RuntimeInternetTlsServer() = default;
RuntimeInternetTlsServer::RuntimeInternetTlsServer(RuntimeInternetTlsServer&&) noexcept = default;
RuntimeInternetTlsServer& RuntimeInternetTlsServer::operator=(RuntimeInternetTlsServer&&) noexcept = default;

bool RuntimeInternetTlsServer::open(RuntimeInternetTlsServerConfig config, std::string& error) {
    close();
    error.clear();
    if (config.maximumConnections == 0
        || config.maximumConnections > runtimeInternetTlsMaximumConnections
        || !validLimits(config.limits)) {
        error = "TLS server limits are invalid";
        return false;
    }
    auto* context = RuntimeInternetTlsCertificateInterop::nativeCertificate(config.serverCertificate);
    if (!context || SSL_CTX_up_ref(context) != 1) {
        error = "TLS server certificate is unavailable";
        return false;
    }
    auto candidate = std::make_unique<Impl>();
    candidate->context.reset(context);
    candidate->listener = listenSocket(config, candidate->port, error);
    if (!candidate->listener) return false;
    candidate->limits = config.limits;
    candidate->maximumConnections = config.maximumConnections;
    impl_ = std::move(candidate);
    return true;
}

std::vector<RuntimeInternetTlsServerEvent> RuntimeInternetTlsServer::poll(std::uint64_t now) {
    using Event = RuntimeInternetTlsServerEventKind;
    std::vector<RuntimeInternetTlsServerEvent> events;
    if (!isOpen()) return events;
    // Limit work even when incoming connections fail to initialize.
    for (std::size_t accepted = 0; accepted < impl_->maximumConnections
         && impl_->peers.size() < impl_->maximumConnections; ++accepted) {
        sockaddr_in peer{};
        socklen_t length = sizeof(peer);
        Socket socket(::accept4(impl_->listener.get(), reinterpret_cast<sockaddr*>(&peer),
            &length, SOCK_NONBLOCK | SOCK_CLOEXEC));
        if (!socket) {
            const int code = errno;
            if (!retrySocket(code)) {
                events.push_back({Event::Rejected, 0, {}, socketError("accepting TLS connection", code)});
            }
            break;
        }
        std::array<char, INET_ADDRSTRLEN> address{};
        (void)::inet_ntop(AF_INET, &peer.sin_addr, address.data(), address.size());
        setTcpNoDelay(socket.get());
        auto connection = std::make_unique<Connection>(std::move(socket));
        if (!connection->bind(impl_->context.get(), true)) {
            events.push_back({Event::Rejected, 0, address.data(), connection->error});
            continue;
        }
        connection->startHandshake(now, impl_->limits.handshakeTimeoutMilliseconds);
        impl_->peers.emplace(impl_->nextId++, Impl::Peer{std::move(connection), address.data()});
    }
    for (auto it = impl_->peers.begin(); it != impl_->peers.end();) {
        auto& peer = it->second;
        auto& connection = *peer.connection;
        if (connection.state == TlsState::Handshaking) {
            bool progressed = false;
            (void)connection.advanceHandshake(now, progressed);
        }
        if (connection.state == TlsState::Failed) {
            events.push_back({Event::Rejected, it->first, peer.address, connection.error});
            it = impl_->peers.erase(it);
            continue;
        }
        if (connection.state == TlsState::Open) {
            if (!peer.announced) {
                peer.announced = true;
                events.push_back({Event::HandshakeComplete, it->first, peer.address, {}});
            } else if (connection.peerGoneBeforeHandoff()) {
                events.push_back({Event::Disconnected, it->first, peer.address,
                    "TLS peer disconnected before application authentication"});
                it = impl_->peers.erase(it);
                continue;
            }
        }
        ++it;
    }
    return events;
}

std::unique_ptr<RuntimeInternetAuthenticatedTcpStream>
RuntimeInternetTlsServer::takeApplicationAuthenticatedStream(
    std::uint64_t id, StreamIdentity identity, std::string& error
) {
    error.clear();
    if (!validIdentity(identity)) {
        error = "authenticated TLS stream identity is incomplete";
        return {};
    }
    if (!isOpen()) {
        error = "TLS server is closed";
        return {};
    }
    const auto found = impl_->peers.find(id);
    if (found == impl_->peers.end() || found->second.connection->state != TlsState::Open) {
        error = "TLS server connection is not ready";
        return {};
    }
    auto stream = std::make_unique<AuthenticatedStream>(
        std::move(found->second.connection), std::move(identity));
    impl_->peers.erase(found);
    return stream;
}

bool RuntimeInternetTlsServer::disconnect(std::uint64_t id) noexcept {
    return impl_ && impl_->peers.erase(id) != 0;
}

bool RuntimeInternetTlsServer::isOpen() const { return impl_ && impl_->listener; }
std::uint16_t RuntimeInternetTlsServer::port() const { return impl_ ? impl_->port : 0; }
std::size_t RuntimeInternetTlsServer::connectionCount() const {
    return impl_ ? impl_->peers.size() : 0;
}
void RuntimeInternetTlsServer::close() noexcept { impl_.reset(); }
