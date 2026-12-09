// OS-protected per-origin session token storage and external URL validation for HubClient (hub_client.hpp).
// - Windows: DPAPI (CryptProtectData/CryptUnprotectData with kEntropy = "ants-hub-session-v1", preserved for upgrade compatibility).
// - macOS: Keychain (Security.framework SecItem* API, keyed by service "org.playants.ants.hub" and canonical origin).
// - Linux: libsecret-1.so.0 via runtime dlopen (no build-time libsecret-dev requirement), with hardened POSIX fallback.
// - POSIX fallback: atomic temp file with random suffix, O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode 0600, fstat owner/mode check.
#include "ants_app/hub_client.hpp"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

#if defined(__has_include)
  #if __has_include(<SDL.h>)
    #include <SDL.h>
  #elif __has_include(<SDL2/SDL.h>)
    #include <SDL2/SDL.h>
  #endif
#else
  #include <SDL2/SDL.h>
#endif

#include "ants_app/start_menu.hpp"
#include "ants_net/address.hpp"
#include "ants_net/protocol.hpp"

#if !defined(__EMSCRIPTEN__)
#include "ants_net/tls.hpp"
#if defined(_WIN32)
#include <windows.h>
#include <wincrypt.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#elif defined(__linux__)
#include <dlfcn.h>
#endif
#endif
#endif

namespace ants::app {

namespace {

namespace fs = std::filesystem;

constexpr const char* kProdHubOrigin = "https://play.playants.org";

#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
uint64_t steady_now_ms() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}
#endif

std::string hex_u64(uint64_t v) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(16u, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<size_t>(i)] = kHex[v & 0x0Fu];
        v >>= 4u;
    }
    return out;
}

bool valid_origin_header(const std::string& origin) noexcept {
    if (origin.empty() || origin.size() > 512u) return false;
    for (const char c : origin) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u <= 0x20u || u >= 0x7Fu) return false;
    }
    return true;
}

bool save_raw_protected_blob(const std::string& path, const std::string& payload, std::string* error) {
    if (path.empty() || payload.empty()) {
        if (error != nullptr) *error = "Invalid session token or storage path.";
        return false;
    }
#if defined(__EMSCRIPTEN__)
    (void)payload;
    if (error != nullptr) *error = "OS token storage is unavailable in browser builds.";
    return false;
#elif defined(_WIN32)
    static constexpr const char kEntropy[] = "ants-hub-session-v1";
    DATA_BLOB in_blob{};
    in_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(payload.data()));
    in_blob.cbData = static_cast<DWORD>(payload.size());
    DATA_BLOB entropy_blob{};
    entropy_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
    entropy_blob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1u);
    DATA_BLOB out_blob{};
    if (!CryptProtectData(&in_blob, L"AntsHubSession", &entropy_blob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        if (error != nullptr) *error = "Windows DPAPI encryption failed.";
        return false;
    }

    const fs::path dest(path);
    std::error_code ec;
    if (!dest.parent_path().empty()) fs::create_directories(dest.parent_path(), ec);
    uint8_t rnd[8] = {};
    {
        std::lock_guard<std::mutex> lk(app_tls_mutex());
        (void)net::tls_random(rnd, sizeof(rnd));
    }
    uint64_t rval = 0u;
    std::memcpy(&rval, rnd, sizeof(rval));
    const fs::path tmp = dest.parent_path() / (dest.filename().string() + "." + hex_u64(rval) + ".tmp");
    bool ok = false;
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (out) {
            out.write(reinterpret_cast<const char*>(out_blob.pbData), static_cast<std::streamsize>(out_blob.cbData));
            out.flush();
            ok = static_cast<bool>(out);
        }
    }
    LocalFree(out_blob.pbData);
    if (!ok) {
        fs::remove(tmp, ec);
        if (error != nullptr) *error = "Could not write encrypted token file.";
        return false;
    }
    fs::rename(tmp, dest, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(dest, rm_ec);
        ec.clear();
        fs::rename(tmp, dest, ec);
        if (ec) {
            fs::remove(tmp, rm_ec);
            if (error != nullptr) *error = "Could not finalize encrypted token file.";
            return false;
        }
    }
    return true;
#else
    const fs::path dest(path);
    std::error_code ec;
    if (!dest.parent_path().empty()) {
        fs::create_directories(dest.parent_path(), ec);
        (void)::chmod(dest.parent_path().c_str(), 0700);
    }
    int fd = -1;
    std::string tmp;
    for (int attempt = 0; attempt < 8; ++attempt) {
        uint8_t rnd[8] = {};
        uint64_t rval = static_cast<uint64_t>(::getpid()) ^ steady_now_ms() ^ static_cast<uint64_t>(attempt);
        bool got_rnd = false;
        {
            std::lock_guard<std::mutex> lk(app_tls_mutex());
            got_rnd = net::tls_random(rnd, sizeof(rnd));
        }
        if (got_rnd) std::memcpy(&rval, rnd, sizeof(rval));
        tmp = (dest.parent_path() / (dest.filename().string() + "." + hex_u64(rval) + ".tmp")).string();
        fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) break;
        if (errno != EEXIST) break;
    }
    if (fd < 0) {
        if (error != nullptr) *error = "Could not create protected token file.";
        return false;
    }
    (void)::fchmod(fd, 0600);
    size_t total = 0u;
    bool write_ok = true;
    while (total < payload.size()) {
        const ssize_t n = ::write(fd, payload.data() + total, payload.size() - total);
        if (n > 0) {
            total += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            write_ok = false;
            break;
        }
    }
    if (write_ok) (void)::fsync(fd);
    ::close(fd);
    if (!write_ok) {
        ::unlink(tmp.c_str());
        if (error != nullptr) *error = "Could not write protected token file.";
        return false;
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        if (error != nullptr) *error = "Could not finalize protected token file.";
        return false;
    }
    (void)::chmod(path.c_str(), 0600);
    return true;
#endif
}

bool load_raw_protected_blob(const std::string& path, std::string& out_payload, std::string* error) {
    wipe_string(out_payload);
    if (path.empty()) return false;
#if defined(__EMSCRIPTEN__)
    if (error != nullptr) *error = "OS token storage is unavailable in browser builds.";
    return false;
#elif defined(_WIN32)
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamsize sz = in.tellg();
    if (sz <= 0 || sz > 65536) {
        if (error != nullptr) *error = "Stored token file is empty or oversized.";
        return false;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> raw(static_cast<size_t>(sz));
    ScopedBytesWipe raw_guard{raw};
    if (!in.read(reinterpret_cast<char*>(raw.data()), sz)) {
        if (error != nullptr) *error = "Could not read stored token file.";
        return false;
    }
    static constexpr const char kEntropy[] = "ants-hub-session-v1";
    DATA_BLOB in_blob{};
    in_blob.pbData = raw.data();
    in_blob.cbData = static_cast<DWORD>(raw.size());
    DATA_BLOB entropy_blob{};
    entropy_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
    entropy_blob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1u);
    DATA_BLOB plain_blob{};
    if (!CryptUnprotectData(&in_blob, nullptr, &entropy_blob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain_blob)) {
        if (error != nullptr) *error = "Windows DPAPI decryption failed.";
        return false;
    }
    out_payload.assign(reinterpret_cast<const char*>(plain_blob.pbData), static_cast<size_t>(plain_blob.cbData));
    SecureZeroMemory(plain_blob.pbData, plain_blob.cbData);
    LocalFree(plain_blob.pbData);
    return true;
#else
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return false;
    }
    if (!S_ISREG(st.st_mode) || st.st_uid != ::geteuid() || (st.st_mode & 0077) != 0) {
        ::close(fd);
        if (error != nullptr) *error = "Stored token file has unsafe type, ownership, or permissions.";
        return false;
    }
    if (st.st_size <= 0 || st.st_size > 65536) {
        ::close(fd);
        if (error != nullptr) *error = "Stored token file is empty or oversized.";
        return false;
    }
    std::vector<uint8_t> raw(static_cast<size_t>(st.st_size));
    ScopedBytesWipe raw_guard{raw};
    size_t total = 0u;
    while (total < raw.size()) {
        const ssize_t n = ::read(fd, raw.data() + total, raw.size() - total);
        if (n > 0) {
            total += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    ::close(fd);
    if (total != raw.size()) {
        if (error != nullptr) *error = "Could not read stored token file.";
        return false;
    }
    out_payload.assign(reinterpret_cast<const char*>(raw.data()), raw.size());
    return true;
#endif
}

bool parse_stored_token_payload(const std::string& payload,
                                const std::string* expected_origin,
                                std::string& out_token,
                                std::string* error,
                                bool* was_legacy) {
    wipe_string(out_token);
    if (was_legacy != nullptr) *was_legacy = false;
    std::string trimmed = payload;
    ScopedStringWipe trim_guard{trimmed};
    while (!trimmed.empty() && (trimmed.back() == '\n' || trimmed.back() == '\r')) trimmed.pop_back();

    if (trimmed.compare(0u, 3u, "v2\n") == 0) {
        const size_t sep = trimmed.find('\n', 3u);
        if (sep == std::string::npos) {
            if (error != nullptr) *error = "Stored token record is malformed.";
            return false;
        }
        const std::string stored_origin = trimmed.substr(3u, sep - 3u);
        std::string candidate = trimmed.substr(sep + 1u);
        ScopedStringWipe cand_guard{candidate};
        if (expected_origin != nullptr && stored_origin != *expected_origin) {
            if (error != nullptr) *error = "Stored token does not match the current server origin.";
            return false;
        }
        if (!is_valid_hub_session_token(candidate)) {
            if (error != nullptr) *error = "Stored token failed shape validation.";
            return false;
        }
        out_token = std::move(candidate);
        return true;
    }

    // Legacy bare 32-hex token (pre-origin-binding): only accepted without an expected_origin (compat API)
    // or strictly for https://play.playants.org (seamless upgrade migration for existing users).
    if (expected_origin != nullptr && *expected_origin != kProdHubOrigin) {
        if (error != nullptr) *error = "Legacy unscoped token is only valid for the default production server.";
        return false;
    }
    if (!is_valid_hub_session_token(trimmed)) {
        if (error != nullptr) *error = "Stored token failed shape validation.";
        return false;
    }
    if (was_legacy != nullptr) *was_legacy = true;
    out_token = std::move(trimmed);
    return true;
}

#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)
constexpr const char* kKeychainService = "org.playants.ants.hub";

bool macos_keychain_save(const std::string& origin, const std::string& token) {
    if (origin.empty() || !is_valid_hub_session_token(token)) return false;
    CFStringRef svc = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(kKeychainService),
                                              static_cast<CFIndex>(std::strlen(kKeychainService)), kCFStringEncodingUTF8, false);
    CFStringRef acct = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(origin.data()),
                                               static_cast<CFIndex>(origin.size()), kCFStringEncodingUTF8, false);
    CFDataRef val = CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(token.data()), static_cast<CFIndex>(token.size()));
    if (!svc || !acct || !val) {
        if (svc) CFRelease(svc);
        if (acct) CFRelease(acct);
        if (val) CFRelease(val);
        return false;
    }
    const void* qkeys[] = {kSecClass, kSecAttrService, kSecAttrAccount};
    const void* qvals[] = {kSecClassGenericPassword, svc, acct};
    CFDictionaryRef query = CFDictionaryCreate(kCFAllocatorDefault, qkeys, qvals, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void* ukeys[] = {kSecValueData};
    const void* uvals[] = {val};
    CFDictionaryRef update = CFDictionaryCreate(kCFAllocatorDefault, ukeys, uvals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    OSStatus st = SecItemUpdate(query, update);
    if (st == errSecItemNotFound) {
        const void* akeys[] = {kSecClass, kSecAttrService, kSecAttrAccount, kSecValueData, kSecAttrAccessible};
        const void* avals[] = {kSecClassGenericPassword, svc, acct, val, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly};
        CFDictionaryRef add_dict = CFDictionaryCreate(kCFAllocatorDefault, akeys, avals, 5, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        st = SecItemAdd(add_dict, nullptr);
        CFRelease(add_dict);
    }
    CFRelease(update);
    CFRelease(query);
    CFRelease(val);
    CFRelease(acct);
    CFRelease(svc);
    return st == errSecSuccess;
}

bool macos_keychain_load(const std::string& origin, std::string& out_token) {
    wipe_string(out_token);
    if (origin.empty()) return false;
    CFStringRef svc = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(kKeychainService),
                                              static_cast<CFIndex>(std::strlen(kKeychainService)), kCFStringEncodingUTF8, false);
    CFStringRef acct = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(origin.data()),
                                               static_cast<CFIndex>(origin.size()), kCFStringEncodingUTF8, false);
    if (!svc || !acct) {
        if (svc) CFRelease(svc);
        if (acct) CFRelease(acct);
        return false;
    }
    const void* keys[] = {kSecClass, kSecAttrService, kSecAttrAccount, kSecReturnData, kSecMatchLimit};
    const void* vals[] = {kSecClassGenericPassword, svc, acct, kCFBooleanTrue, kSecMatchLimitOne};
    CFDictionaryRef query = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 5, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFTypeRef result = nullptr;
    const OSStatus st = SecItemCopyMatching(query, &result);
    CFRelease(query);
    CFRelease(acct);
    CFRelease(svc);
    if (st != errSecSuccess || result == nullptr) return false;
    bool ok = false;
    if (CFGetTypeID(result) == CFDataGetTypeID()) {
        CFDataRef data = static_cast<CFDataRef>(result);
        const CFIndex len = CFDataGetLength(data);
        if (len > 0 && len <= 256) {
            std::string candidate(reinterpret_cast<const char*>(CFDataGetBytePtr(data)), static_cast<size_t>(len));
            if (is_valid_hub_session_token(candidate)) {
                out_token = std::move(candidate);
                ok = true;
            } else {
                wipe_string(candidate);
            }
        }
    }
    CFRelease(result);
    return ok;
}

void macos_keychain_clear(const std::string& origin) {
    if (origin.empty()) return;
    CFStringRef svc = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(kKeychainService),
                                              static_cast<CFIndex>(std::strlen(kKeychainService)), kCFStringEncodingUTF8, false);
    CFStringRef acct = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(origin.data()),
                                               static_cast<CFIndex>(origin.size()), kCFStringEncodingUTF8, false);
    if (!svc || !acct) {
        if (svc) CFRelease(svc);
        if (acct) CFRelease(acct);
        return;
    }
    const void* keys[] = {kSecClass, kSecAttrService, kSecAttrAccount};
    const void* vals[] = {kSecClassGenericPassword, svc, acct};
    CFDictionaryRef query = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    (void)SecItemDelete(query);
    CFRelease(query);
    CFRelease(acct);
    CFRelease(svc);
}
#endif

#if defined(__linux__) && !defined(__EMSCRIPTEN__)
// ABI-stable runtime dlopen bridge to libsecret-1.so.0 (no build-time libsecret-dev header requirement).
struct LibSecretAttr {
    const char* name;
    int type;  // 0 = SECRET_SCHEMA_ATTRIBUTE_STRING
};
struct LibSecretSchema {
    const char* name;
    int flags;  // 0 = SECRET_SCHEMA_NONE
    LibSecretAttr attributes[32];
    int reserved;
    void* reserved1;
    void* reserved2;
    void* reserved3;
    void* reserved4;
    void* reserved5;
    void* reserved6;
    void* reserved7;
};
struct LibSecretApi {
    using StoreFn = int (*)(const LibSecretSchema*, const char*, const char*, const char*, void*, void**, ...);
    using LookupFn = char* (*)(const LibSecretSchema*, void*, void**, ...);
    using ClearFn = int (*)(const LibSecretSchema*, void*, void**, ...);
    using FreePwFn = void (*)(char*);
    using FreeErrFn = void (*)(void*);

    StoreFn store{nullptr};
    LookupFn lookup{nullptr};
    ClearFn clear{nullptr};
    FreePwFn free_pw{nullptr};
    FreeErrFn free_err{nullptr};
    bool ready{false};

    static const LibSecretApi& get() {
        static const LibSecretApi api = []() {
            LibSecretApi out{};
            void* handle = dlopen("libsecret-1.so.0", RTLD_LAZY | RTLD_LOCAL);
            if (!handle) return out;
            auto load_sym = [&](auto& dst, const char* name) {
                void* sym = dlsym(handle, name);
                if (sym != nullptr) std::memcpy(&dst, &sym, sizeof(dst));
            };
            load_sym(out.store, "secret_password_store_sync");
            load_sym(out.lookup, "secret_password_lookup_sync");
            load_sym(out.clear, "secret_password_clear_sync");
            load_sym(out.free_pw, "secret_password_free");
            load_sym(out.free_err, "g_error_free");
            out.ready = out.store && out.lookup && out.clear && out.free_pw && out.free_err;
            return out;
        }();
        return api;
    }

    static const LibSecretSchema& schema() {
        static const LibSecretSchema s = {
            "org.playants.ants.hub",
            0,
            {{"service", 0}, {"origin", 0}, {nullptr, 0}},
            0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr
        };
        return s;
    }
};

bool linux_libsecret_save(const std::string& origin, const std::string& token) {
    const LibSecretApi& api = LibSecretApi::get();
    if (!api.ready || origin.empty() || !is_valid_hub_session_token(token)) return false;
    void* gerr = nullptr;
    const std::string label = "Ants Hub Session (" + origin + ")";
    const int ok = api.store(&LibSecretApi::schema(), "default", label.c_str(), token.c_str(), nullptr, &gerr,
                             "service", "org.playants.ants.hub", "origin", origin.c_str(), static_cast<const char*>(nullptr));
    if (gerr != nullptr) api.free_err(gerr);
    return ok != 0 && gerr == nullptr;
}

bool linux_libsecret_load(const std::string& origin, std::string& out_token) {
    wipe_string(out_token);
    const LibSecretApi& api = LibSecretApi::get();
    if (!api.ready || origin.empty()) return false;
    void* gerr = nullptr;
    char* pw = api.lookup(&LibSecretApi::schema(), nullptr, &gerr,
                          "service", "org.playants.ants.hub", "origin", origin.c_str(), static_cast<const char*>(nullptr));
    if (gerr != nullptr) {
        api.free_err(gerr);
        if (pw != nullptr) api.free_pw(pw);
        return false;
    }
    if (pw == nullptr) return false;
    std::string candidate(pw);
    api.free_pw(pw);
    if (!is_valid_hub_session_token(candidate)) {
        wipe_string(candidate);
        return false;
    }
    out_token = std::move(candidate);
    return true;
}

void linux_libsecret_clear(const std::string& origin) {
    const LibSecretApi& api = LibSecretApi::get();
    if (!api.ready || origin.empty()) return;
    void* gerr = nullptr;
    (void)api.clear(&LibSecretApi::schema(), nullptr, &gerr,
                    "service", "org.playants.ants.hub", "origin", origin.c_str(), static_cast<const char*>(nullptr));
    if (gerr != nullptr) api.free_err(gerr);
}
#endif

}  // namespace

namespace detail {

bool hub_os_keyring_save(const std::string& origin, const std::string& token) {
#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)
    return macos_keychain_save(origin, token);
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
    return linux_libsecret_save(origin, token);
#else
    (void)origin;
    (void)token;
    return false;
#endif
}

bool hub_os_keyring_load(const std::string& origin, std::string& out_token) {
#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)
    return macos_keychain_load(origin, out_token);
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
    return linux_libsecret_load(origin, out_token);
#else
    (void)origin;
    wipe_string(out_token);
    return false;
#endif
}

void hub_os_keyring_clear(const std::string& origin) {
#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)
    macos_keychain_clear(origin);
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
    linux_libsecret_clear(origin);
#else
    (void)origin;
#endif
}

}  // namespace detail

std::string hub_origin_key(const HttpBaseUrl& base) {
    if (base.host.empty()) return {};
    HttpBaseUrl origin_only;
    origin_only.tls = base.tls;
    origin_only.host = base.host;
    origin_only.port = base.port;
    return format_http_base_url(origin_only);
}

std::string default_hub_token_store_path() {
#if defined(__EMSCRIPTEN__)
    return {};
#else
    char* pref = SDL_GetPrefPath("Ants", "Ants");
    if (pref == nullptr) return {};
    const fs::path p = fs::path(pref) / "hub_session.dat";
    SDL_free(pref);
    return p.string();
#endif
}

std::string hub_token_store_path_for_origin(const std::string& base_store_path, const HttpBaseUrl& origin) {
    if (base_store_path.empty()) return {};
    const std::string key = hub_origin_key(origin);
    if (key.empty()) return {};
    const uint64_t digest = net::hash_bytes(reinterpret_cast<const uint8_t*>(key.data()), key.size());
    const fs::path base(base_store_path);
    const std::string stem = base.stem().string();
    const std::string ext = base.extension().string();
    return (base.parent_path() / (stem + "_" + hex_u64(digest) + (ext.empty() ? ".dat" : ext))).string();
}

bool hub_token_store_save(const std::string& path, const std::string& token, std::string* error) {
    if (path.empty() || !is_valid_hub_session_token(token)) {
        if (error != nullptr) *error = "Invalid session token or storage path.";
        return false;
    }
    return save_raw_protected_blob(path, token, error);
}

bool hub_token_store_save_for_origin(const std::string& path, const std::string& origin, const std::string& token, std::string* error) {
    if (path.empty() || !valid_origin_header(origin) || !is_valid_hub_session_token(token)) {
        if (error != nullptr) *error = "Invalid session token, origin, or storage path.";
        return false;
    }
    std::string payload = "v2\n" + origin + "\n" + token;
    ScopedStringWipe payload_guard{payload};
    return save_raw_protected_blob(path, payload, error);
}

bool hub_token_store_load(const std::string& path, std::string& out_token, std::string* error) {
    std::string payload;
    ScopedStringWipe payload_guard{payload};
    if (!load_raw_protected_blob(path, payload, error)) return false;
    return parse_stored_token_payload(payload, nullptr, out_token, error, nullptr);
}

bool hub_token_store_load_for_origin(const std::string& path,
                                     const std::string& expected_origin,
                                     std::string& out_token,
                                     std::string* error,
                                     bool* was_legacy) {
    wipe_string(out_token);
    if (was_legacy != nullptr) *was_legacy = false;
    if (!valid_origin_header(expected_origin)) {
        if (error != nullptr) *error = "Invalid expected server origin.";
        return false;
    }
    std::string payload;
    ScopedStringWipe payload_guard{payload};
    if (!load_raw_protected_blob(path, payload, error)) return false;
    return parse_stored_token_payload(payload, &expected_origin, out_token, error, was_legacy);
}

bool hub_token_store_clear(const std::string& path) {
    if (path.empty()) return true;
    std::error_code ec;
    fs::remove(fs::path(path), ec);
    return !ec;
}

bool is_safe_external_url(const std::string& url, bool release_build) noexcept {
    if (url.empty() || url.size() > 2048u) return false;
    for (const char raw_ch : url) {
        const unsigned char u = static_cast<unsigned char>(raw_ch);
        if (u <= 0x20u || u >= 0x7Fu) return false;
        const bool allowed = (raw_ch >= 'A' && raw_ch <= 'Z') ||
                             (raw_ch >= 'a' && raw_ch <= 'z') ||
                             (raw_ch >= '0' && raw_ch <= '9') ||
                             raw_ch == '-' || raw_ch == '.' || raw_ch == '_' || raw_ch == '~' ||
                             raw_ch == ':' || raw_ch == '/' || raw_ch == '?' || raw_ch == '=' ||
                             raw_ch == '&' || raw_ch == '%' || raw_ch == '[' || raw_ch == ']' ||
                             raw_ch == '+' || raw_ch == ',' || raw_ch == ';';
        if (!allowed) return false;
    }
    const size_t sep = url.find("://");
    if (sep == std::string::npos) return false;
    std::string scheme = url.substr(0u, sep);
    for (char& ch : scheme) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (scheme != "https" && scheme != "http") return false;
    const size_t auth_start = sep + 3u;
    const size_t end_auth = url.find_first_of("/?", auth_start);
    const std::string origin_part = (end_auth == std::string::npos) ? url : url.substr(0u, end_auth);
    HttpBaseUrl parsed;
    std::string why;
    if (!parse_http_base_url(origin_part, parsed, why)) return false;
    if (!parsed.tls && (release_build || !net::is_strict_dev_loopback(parsed.host))) return false;
    if (!is_url_allowed_in_build(origin_part, release_build)) return false;
    return true;
}

bool is_valid_hub_login_url(const std::string& url, const HttpBaseUrl& expected_base, bool release_build) noexcept {
    if (!is_safe_external_url(url, release_build)) return false;
    if (!url_matches_origin(url, expected_base)) return false;
    const size_t sep = url.find("://");
    if (sep == std::string::npos) return false;
    const size_t slash = url.find('/', sep + 3u);
    if (slash == std::string::npos) return false;
    const std::string expected_prefix = expected_base.base_path + "/hub/login?desktop=";
    if (url.compare(slash, expected_prefix.size(), expected_prefix) != 0) return false;
    const std::string_view code(url.data() + slash + expected_prefix.size(), url.size() - (slash + expected_prefix.size()));
    if (code.empty() || code.size() > 128u) return false;
    for (const char ch : code) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
        if (!ok) return false;
    }
    return true;
}

}  // namespace ants::app
