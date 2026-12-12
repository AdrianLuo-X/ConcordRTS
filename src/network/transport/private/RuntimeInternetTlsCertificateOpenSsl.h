#pragma once

#include "network/transport/RuntimeInternetTlsCredentials.h"

#include <openssl/ssl.h>

#include <memory>
#include <string>

using RuntimeInternetTlsOpenSslContext =
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>;

struct RuntimeInternetTlsServerCertificate::Impl {
    SSL_CTX* context = nullptr;
};

struct RuntimeInternetTlsPeerTrust::Impl {
    X509_STORE* store = nullptr;
};

// Each view borrows its native object. The client and listener obtain their
// own references during begin() and open(), respectively.
class RuntimeInternetTlsCertificateInterop {
public:
    explicit RuntimeInternetTlsCertificateInterop(SSL_CTX* context) noexcept
        : certificate_{context} {}
    explicit RuntimeInternetTlsCertificateInterop(X509_STORE* store) noexcept
        : trust_{store} {}
    RuntimeInternetTlsCertificateInterop(
        const RuntimeInternetTlsCertificateInterop&
    ) = delete;
    RuntimeInternetTlsCertificateInterop& operator=(
        const RuntimeInternetTlsCertificateInterop&
    ) = delete;

    RuntimeInternetTlsServerCertificate serverCertificate() const noexcept {
        return certificate_.context
            ? RuntimeInternetTlsServerCertificate(&certificate_)
            : RuntimeInternetTlsServerCertificate{};
    }
    RuntimeInternetTlsPeerTrust peerTrust() const noexcept {
        return trust_.store
            ? RuntimeInternetTlsPeerTrust(&trust_)
            : RuntimeInternetTlsPeerTrust{};
    }
    static SSL_CTX* nativeCertificate(
        RuntimeInternetTlsServerCertificate certificate
    ) noexcept {
        return certificate.impl_ ? certificate.impl_->context : nullptr;
    }
    static X509_STORE* nativePeerTrust(
        RuntimeInternetTlsPeerTrust trust
    ) noexcept {
        return trust.impl_ ? trust.impl_->store : nullptr;
    }

private:
    RuntimeInternetTlsServerCertificate::Impl certificate_;
    RuntimeInternetTlsPeerTrust::Impl trust_;
};

RuntimeInternetTlsOpenSslContext makeRuntimeInternetTlsOpenSslContext(
    bool server,
    std::string& errorMessage
);
