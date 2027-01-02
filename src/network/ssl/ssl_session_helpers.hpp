#ifndef NEFORCE_SRC_NETWORK_SSL_SSL_SESSION_HELPERS_HPP__
#define NEFORCE_SRC_NETWORK_SSL_SSL_SESSION_HELPERS_HPP__
#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/memory_view.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include "ssl_revocation.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

inline tls_session attach_session_verification(const tls_session& session, const string_view identity,
                                               const bool verify_peer, const size_t verify_depth,
                                               const ssl_revocation_policy policy, const bool ocsp_stapling,
                                               const bool require_ocsp_stapling) {
    if (!session.is_valid()) {
        return session;
    }
    tls_session_verification verification;
    if (!identity.empty()) {
        verification.identity = string(identity.data(), identity.size());
    }
    verification.verify_peer = verify_peer;
    verification.ocsp_stapling = ocsp_stapling;
    verification.require_ocsp_stapling = require_ocsp_stapling;
    verification.verify_depth = verify_depth;
    verification.revocation_policy = policy;
    return session.with_verification(verification);
}

inline bool session_verification_usable(const tls_session& session, const string_view identity, const bool verify_peer,
                                        const size_t verify_depth, const ssl_revocation_policy policy,
                                        const bool ocsp_stapling, const bool require_ocsp_stapling,
                                        const x509_store& trust_store,
                                        const x509_purpose purpose = x509_purpose::server_auth) {
    if (!session.is_valid() || !session.resumable()) {
        return false;
    }
    const optional<tls_session_verification> verification = session.verification();
    if (verification.has_value()) {
        if (verification->verify_peer != verify_peer || verification->identity != identity ||
            verification->verify_depth != verify_depth || verification->revocation_policy != policy ||
            verification->ocsp_stapling != ocsp_stapling ||
            verification->require_ocsp_stapling != require_ocsp_stapling) {
            return false;
        }
    } else if (verify_peer) {
        return false;
    }
    if (!verify_peer) {
        return true;
    }
    vector<x509_cert> chain;
    chain.reserve(session.peer_certificates().size());
    for (const byte_vector& encoded: session.peer_certificates()) {
        const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(encoded.data(), encoded.size()));
        if (!certificate) {
            return false;
        }
        chain.push_back(*certificate);
    }
    if (chain.empty()) {
        return false;
    }
    if (certificate_requires_ocsp_stapling(chain.front())) {
        // A resumed handshake cannot carry a fresh stapled OCSP response.
        // Fall back to a full handshake so the peer can provide the required response.
        return false;
    }
    if (!trust_store.verify(chain, identity, verify_depth, purpose)) {
        return false;
    }
    if (require_ocsp_stapling) {
        return false;
    }
    return true;
}

inline bool cached_client_chain_usable(const tls_session& session, const x509_store& trust_store,
                                       const size_t verify_depth,
                                       const x509_purpose purpose = x509_purpose::client_auth) {
    if (!session.is_valid() || session.client_certificate_fingerprint().empty()) {
        return false;
    }
    vector<x509_cert> chain;
    chain.reserve(session.peer_certificates().size());
    for (const byte_vector& encoded: session.peer_certificates()) {
        const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(encoded.data(), encoded.size()));
        if (!certificate) {
            return false;
        }
        chain.push_back(*certificate);
    }
    if (chain.empty()) {
        return false;
    }
    const byte_vector leaf_fingerprint = SHA256::hash(chain.front().der().view());
    if (!constant_time_equal(leaf_fingerprint.view(), session.client_certificate_fingerprint())) {
        return false;
    }
    if (!trust_store.verify(chain, string_view(), verify_depth, purpose)) {
        return false;
    }
    return true;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_NETWORK_SSL_SSL_SESSION_HELPERS_HPP__
