#include "vault.h"

#include <sodium.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace cells {

namespace {
constexpr std::string_view kSealed = "cells-sealed:1:", kLock = "cells-lock:1:";
constexpr size_t kName = 11, kKey = crypto_aead_xchacha20poly1305_ietf_KEYBYTES, kNonce = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, kTag = crypto_aead_xchacha20poly1305_ietf_ABYTES;
constexpr size_t kBlock = 32;  // texts are filled up to this, so that the file doesn't say how long a short one is
constexpr int kBase = sodium_base64_VARIANT_URLSAFE_NO_PADDING;
using Bytes = std::vector<unsigned char>;
const unsigned char* raw(std::string_view s) { return reinterpret_cast<const unsigned char*>(s.data()); }

bool ready() { static const bool ok = sodium_init() >= 0; return ok; }
std::string encode(const unsigned char* p, size_t n) {
    std::string s(sodium_base64_ENCODED_LEN(n, kBase), '\0');
    sodium_bin2base64(s.data(), s.size(), p, n, kBase);
    s.pop_back();  // the zero at the end
    return s;
}
bool decode(std::string_view s, Bytes& out) {
    out.resize(s.size() * 3 / 4 + 1);
    size_t n = 0;
    if (sodium_base642bin(out.data(), out.size(), s.data(), s.size(), nullptr, &n, nullptr, kBase) != 0) return false;
    out.resize(n);
    return true;
}
std::shared_ptr<unsigned char> newKey() {
    auto* p = static_cast<unsigned char*>(sodium_malloc(kKey));
    return p ? std::shared_ptr<unsigned char>(p, [](unsigned char* q) { sodium_free(q); }) : nullptr;
}
// The nonce and then the encrypted text, as letters. `about` is not secret, but nothing opens if it was changed
std::string lockUp(const unsigned char* key, const unsigned char* text, size_t n, const std::string& about) {
    Bytes out(kNonce + n + kTag);
    randombytes_buf(out.data(), kNonce);
    crypto_aead_xchacha20poly1305_ietf_encrypt(out.data() + kNonce, nullptr, text, n, raw(about), about.size(), nullptr, out.data(), key);
    return encode(out.data(), out.size());
}
bool openUp(const unsigned char* key, std::string_view s, const std::string& about, Bytes& out) {
    Bytes in;
    if (!decode(s, in) || in.size() < kNonce + kTag) return false;
    out.resize(in.size() - kNonce - kTag);
    unsigned char none;
    return crypto_aead_xchacha20poly1305_ietf_decrypt(out.empty() ? &none : out.data(), nullptr, nullptr, in.data() + kNonce, in.size() - kNonce, raw(about), about.size(), in.data(), key) == 0;
}

// cells-lock:1:<name>:<passes>:<KiB>:<salt>:<the key, encrypted>
struct Lock {
    std::string name, salt, key;
    int passes = 0, memory = 0;
    std::string head() const { return std::string(kLock) + name + ":" + std::to_string(passes) + ":" + std::to_string(memory) + ":" + salt; }
};
bool parse(const std::string& s, Lock& l) {
    if (s.size() > 400 || s.compare(0, kLock.size(), kLock) != 0) return false;
    std::vector<std::string> p;
    for (size_t a = kLock.size();;) { const size_t e = std::min(s.find(':', a), s.size()); p.push_back(s.substr(a, e - a)); if (e == s.size()) break; a = e + 1; }
    if (p.size() != 5 || p[0].size() != kName || p[1].size() > 2 || p[2].size() > 7) return false;
    l = {p[0], p[3], p[4], std::atoi(p[1].c_str()), std::atoi(p[2].c_str())};
    // Files come from anyone: one mustn't keep the computer busy for hours
    return l.passes >= 1 && l.passes <= 20 && l.memory >= 8 && l.memory <= 1024 * 1024;
}
std::shared_ptr<unsigned char> fromPassword(const Lock& l, const std::string& password) {
    Bytes salt;
    auto k = newKey();
    if (!k || !decode(l.salt, salt) || salt.size() != crypto_pwhash_SALTBYTES) return nullptr;
    return crypto_pwhash(k.get(), kKey, password.data(), password.size(), salt.data(), l.passes, size_t(l.memory) * 1024, crypto_pwhash_ALG_ARGON2ID13) == 0 ? k : nullptr;
}
std::string close(const std::string& name, const unsigned char* key, const std::string& password) {
    unsigned char salt[crypto_pwhash_SALTBYTES];
    randombytes_buf(salt, sizeof salt);
    Lock l{name, encode(salt, sizeof salt), {}, int(crypto_pwhash_OPSLIMIT_MODERATE), int(crypto_pwhash_MEMLIMIT_MODERATE / 1024)};
    const auto k = fromPassword(l, password);
    return k ? l.head() + ":" + lockUp(k.get(), key, kKey, l.head()) : std::string();
}
std::shared_ptr<unsigned char> openLock(const Lock& l, const std::string& password) {
    const auto k = fromPassword(l, password);
    Bytes b;
    if (!k || !openUp(k.get(), l.key, l.head(), b)) return nullptr;
    auto key = b.size() == kKey ? newKey() : nullptr;
    if (key) std::copy(b.begin(), b.end(), key.get());
    sodium_memzero(b.data(), b.size());
    return key;
}
}  // namespace

bool isSealed(std::string_view s) {
    if (s.size() < kSealed.size() + kName + 1 + (kNonce + kTag) * 4 / 3 || s.substr(0, kSealed.size()) != kSealed || s[kSealed.size() + kName] != ':') return false;
    return std::all_of(s.begin() + kSealed.size() + kName + 1, s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; });
}
const Value& masked(const Value& v) {
    static const Value mask = Value::text(kMask);
    return isSealed(v) ? mask : v;
}

std::string Vault::make(const std::string& password) {
    if (!ready()) return {};
    unsigned char id[8];
    randombytes_buf(id, sizeof id);
    const std::string name = encode(id, sizeof id);
    auto key = newKey();
    if (!key) return {};
    randombytes_buf(key.get(), kKey);
    const std::string lock = close(name, key.get(), password);
    if (!lock.empty()) keys_[name] = key;
    return lock;
}
bool Vault::unlock(const std::string& lock, const std::string& password) {
    Lock l;
    if (!ready() || !parse(lock, l)) return false;
    auto key = openLock(l, password);
    if (!key) return false;
    keys_[l.name] = std::move(key);
    return true;
}
bool Vault::fits(const std::string& lock, const std::string& password) { return Vault().unlock(lock, password); }
std::string Vault::relock(const std::string& lock, const std::string& password) const {
    Lock l;
    if (!ready() || !parse(lock, l)) return {};
    const auto k = keys_.find(l.name);
    return k == keys_.end() ? std::string() : close(l.name, k->second.get(), password);
}
bool Vault::open(const std::string& lock) const { Lock l; return parse(lock, l) && keys_.count(l.name); }
std::optional<std::string> Vault::seal(const std::string& lock, const std::string& text) const {
    Lock l;
    if (!parse(lock, l)) return {};
    const auto k = keys_.find(l.name);
    if (k == keys_.end()) return {};
    Bytes b(text.begin(), text.end());
    b.resize((text.size() / kBlock + 1) * kBlock);
    size_t n = 0;
    if (sodium_pad(&n, b.data(), text.size(), kBlock, b.size()) != 0) return {};
    const std::string head = std::string(kSealed) + l.name + ":";
    std::string out = head + lockUp(k->second.get(), b.data(), n, head);
    sodium_memzero(b.data(), b.size());
    return out;
}
std::optional<std::string> Vault::reveal(std::string_view s) const {
    if (!isSealed(s)) return {};
    const auto k = keys_.find(std::string(s.substr(kSealed.size(), kName)));
    Bytes b;
    if (k == keys_.end() || !openUp(k->second.get(), s.substr(kSealed.size() + kName + 1), std::string(s.substr(0, kSealed.size() + kName + 1)), b)) return {};
    size_t n = 0;
    std::optional<std::string> out;
    if (!b.empty() && sodium_unpad(&n, b.data(), b.size(), kBlock) == 0) out.emplace(b.begin(), b.begin() + n);
    if (!b.empty()) sodium_memzero(b.data(), b.size());
    return out;
}

}  // namespace cells
