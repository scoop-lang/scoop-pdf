#include <openssl/cms.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509_vfy.h>
#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {
using Bytes = unsigned char;
template<class T, auto Destroy>
struct Deleter { void operator()(T* ptr) const { Destroy(ptr); } };
using Bio = std::unique_ptr<BIO, Deleter<BIO, BIO_free>>;
using Key = std::unique_ptr<EVP_PKEY, Deleter<EVP_PKEY, EVP_PKEY_free>>;
using Cert = std::unique_ptr<X509, Deleter<X509, X509_free>>;
using Store = std::unique_ptr<X509_STORE, Deleter<X509_STORE, X509_STORE_free>>;
using Cms = std::unique_ptr<CMS_ContentInfo, Deleter<CMS_ContentInfo, CMS_ContentInfo_free>>;
struct ClearErrors { ~ClearErrors() { ERR_clear_error(); } };
struct Certificates {
    STACK_OF(X509)* chain = sk_X509_new_null();
    ~Certificates() { sk_X509_pop_free(chain, X509_free); }
    bool read(BIO* input) {
        if (!chain) return false;
        while (sk_X509_num(chain) < 64) {
            Cert cert(PEM_read_bio_X509(input, nullptr, nullptr, nullptr));
            if (!cert) {
                ERR_clear_error();
                return sk_X509_num(chain) > 0 && BIO_eof(input);
            }
            if (!sk_X509_push(chain, cert.get())) return false;
            cert.release();
        }
        return false;
    }
};
struct Password {
    const char* bytes;
    int64_t length;
    // Never fall back to OpenSSL's interactive password prompt.
    static int copy(char* dst, int capacity, int, void* data) {
        const auto& pass = *static_cast<Password*>(data);
        if (pass.length < 0 || pass.length > capacity) return -1;
        if (pass.length) std::memcpy(dst, pass.bytes, pass.length);
        return static_cast<int>(pass.length);
    }
};
struct Identity {
    Key key;
    Cert leaf;
    Certificates intermediates;
};
struct Result {
    bool trusted = false;
    std::string subject;
    std::vector<Bytes> der;
};

Bio input(const Bytes* data, int64_t size) {
    if (!data || size < 1 || size > INT_MAX) return {};
    return Bio(BIO_new_mem_buf(data, static_cast<int>(size)));
}

bool checkTrust(CMS_ContentInfo* cms, const Bytes* payload, int64_t n,
                const Bytes* roots, int64_t length) {
    Store store(X509_STORE_new());
    if (!store) return false;
    if (length < 0) {
        if (X509_STORE_set_default_paths(store.get()) != 1) return false;
    } else {
        auto pem = input(roots, length);
        Certificates anchors;
        if (!pem || !anchors.read(pem.get())) return false;
        for (int i = 0; i < sk_X509_num(anchors.chain); ++i) {
            if (X509_STORE_add_cert(store.get(), sk_X509_value(anchors.chain, i)) != 1)
                return false;
        }
    }
    auto data = input(payload, n);
    return data && CMS_verify(cms, nullptr, store.get(), data.get(), nullptr, CMS_BINARY) == 1;
}
}  // namespace

extern "C" {
Identity* scoop_pdf_identity(const Bytes* certs, int64_t certSize, const Bytes* key, int64_t keySize,
                             const char* password, int64_t passwordSize) {
    try {
        ClearErrors clear;
        auto bundle = input(certs, certSize);
        auto pem = input(key, keySize);
        auto identity = std::make_unique<Identity>();
        if (!pem || !bundle || !identity->intermediates.read(bundle.get())) return nullptr;
        identity->leaf.reset(sk_X509_shift(identity->intermediates.chain));
        Password pass{password, passwordSize};
        identity->key.reset(PEM_read_bio_PrivateKey(pem.get(), nullptr, Password::copy, &pass));
        if (!identity->key || !identity->leaf ||
            X509_check_private_key(identity->leaf.get(), identity->key.get()) != 1) return nullptr;
        return identity.release();
    } catch (...) { return nullptr; }
}
void scoop_pdf_identity_drop(Identity* identity) { delete identity; }

Result* scoop_pdf_cms_sign(Identity* identity, const Bytes* payload, int64_t size) {
    try {
        ClearErrors clear;
        auto data = input(payload, size);
        if (!data) return nullptr;
        Cms cms(CMS_sign(identity->leaf.get(), identity->key.get(), identity->intermediates.chain,
                         data.get(), CMS_BINARY | CMS_DETACHED | CMS_NOSMIMECAP));
        if (!cms) return nullptr;
        const int len = i2d_CMS_ContentInfo(cms.get(), nullptr);
        if (len <= 0 || len > 1048576) return nullptr;
        auto result = std::make_unique<Result>();
        result->der.resize(len);
        auto* out = result->der.data();
        if (i2d_CMS_ContentInfo(cms.get(), &out) != len) return nullptr;
        return result.release();
    } catch (...) { return nullptr; }
}

Result* scoop_pdf_cms_verify(const Bytes* payload, int64_t n, const Bytes* der, int64_t count,
                              const Bytes* roots, int64_t rootSize) {
    try {
        ClearErrors clear;
        auto data = input(payload, n);
        if (!data || !der || count <= 0 || count > 1048576) return nullptr;
        const Bytes* cursor = der;
        Cms cms(d2i_CMS_ContentInfo(nullptr, &cursor, static_cast<long>(count)));
        if (!cms || CMS_is_detached(cms.get()) != 1 ||
            sk_CMS_SignerInfo_num(CMS_get0_SignerInfos(cms.get())) != 1 ||
            !std::all_of(cursor, der + count, [](Bytes b) { return b == 0; })) return nullptr;
        // The first pass establishes only integrity, using the embedded leaf.
        // The second pass must succeed independently for the trusted flag.
        if (CMS_verify(cms.get(), nullptr, nullptr, data.get(), nullptr,
                       CMS_BINARY | CMS_NO_SIGNER_CERT_VERIFY) != 1) return nullptr;
        auto result = std::make_unique<Result>();
        auto* signers = CMS_get0_signers(cms.get());
        if (!signers) return nullptr;
        X509* leaf = sk_X509_value(signers, 0);
        sk_X509_free(signers);  // certificates remain owned by cms
        if (!leaf) return nullptr;
        Bio name(BIO_new(BIO_s_mem()));
        if (!name || X509_NAME_print_ex(name.get(), X509_get_subject_name(leaf), 0,
                                        XN_FLAG_RFC2253 & ~ASN1_STRFLGS_ESC_MSB) < 0)
            return nullptr;
        char* text = nullptr;
        const auto length = BIO_get_mem_data(name.get(), &text);
        if (length > 0) result->subject.assign(text, length);
        result->trusted = checkTrust(cms.get(), payload, n, roots, rootSize);
        return result.release();
    } catch (...) { return nullptr; }
}
bool scoop_pdf_cms_trusted(Result* result) { return result->trusted; }
int64_t scoop_pdf_cms_copy(Result* result, void* data, int64_t capacity) {
    const bool signing = !result->der.empty();
    const size_t size = signing ? result->der.size() : result->subject.size();
    const void* ptr = signing ? static_cast<const void*>(result->der.data()) : result->subject.data();
    if (capacity > 0 && size == static_cast<uint64_t>(capacity)) std::memcpy(data, ptr, size);
    return size;
}
void scoop_pdf_cms_drop(Result* result) { delete result; }
}
