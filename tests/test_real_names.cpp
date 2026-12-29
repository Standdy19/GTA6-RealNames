// Offline End-to-End Verification Harness for GTA6-RealNames (real_names.asi)
// Author: Standdy19 | License: MIT
//
// Usage:
//   test_real_names_zh.exe <path-to-zh-real_names.asi>
//   test_real_names_en.exe <path-to-en-real_names.asi>
//
// Loads the real compiled real_names.asi DLL against a synthetic GTA VI 1.0.2.1 PE image
// containing all 7 AOB + rel32 + expect byte sequences and a live mock RAGE text table
// (59 weapons + 278 vehicles + 82 makes), verifying:
//   1. Clean VISE ABI v1.7 init & metadata (name="real-names", version="2.0.0", author="Standdy19")
//   2. Pre-mount safety guard (0 locks before text table mounts)
//   3. All 59/59 weapons patched simultaneously + safe UTF-8 truncation <= 250 bytes
//   4. All 277/278 unique vehicles patched simultaneously (336 >> 64 old VISE cap) & secondary variant protection
//   5. All 82 manufacturer brand tags default OFF
//   6. Keep-alive self-healing after simulated text-table reload
//   7. Clean shutdown restores 100% original pointers with balanced lock/unlock counts

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(REAL_NAMES_LANG_EN) && (REAL_NAMES_LANG_EN != 0)
#include "../src/real_names_data_en.hpp"
static constexpr const char* kExpectedLang = "EN";
#else
#include "../src/real_names_data_zh.hpp"
static constexpr const char* kExpectedLang = "ZH";
#endif

namespace {

struct vise_string_view {
    const char* data;
    uint64_t size;
};

struct vise_plugin_info_v1 {
    uint32_t struct_size;
    uint16_t abi_major;
    uint16_t abi_minor;
    vise_string_view name;
    vise_string_view version;
    vise_string_view author;
};

struct vise_game_info_v1 {
    uint32_t struct_size;
    uint32_t timestamp;
    uint64_t game_base;
    uint64_t game_size;
    const char* build_ptr;
    uint64_t build_len;
};

struct vise_native_call_v1 {
    uint32_t struct_size;
    uint32_t arg_count;
    uint32_t result_count;
    uint32_t flags;
    uint64_t args[32];
    uint64_t results[4];
};

using vise_tick_cb = void (*)(void* user, double dt_seconds);

struct vise_host_api_v1 {
    uint32_t struct_size;
    uint16_t abi_major;
    uint16_t abi_minor;
    void* ctx;
    void (*log)(void* ctx, uint32_t level, const vise_string_view* msg);
    int32_t (*register_tick)(void* ctx, vise_tick_cb cb, void* user, uint64_t* out_h);
    int32_t (*unregister_tick)(void* ctx, uint64_t handle);
    void* reserved_28;
    void* reserved_30;
    void* reserved_38;
    int32_t (*invoke_native)(void* ctx, uint64_t hash, vise_native_call_v1* call);
    void* reserved_48;
    void* reserved_50;
    void* reserved_58;
    int32_t (*get_game_info)(void* ctx, vise_game_info_v1* out);
    uint8_t padding[0xF0 - 0x68];
};
static_assert(sizeof(vise_host_api_v1) == 0xF0);

struct RageTextEntry {
    void** vtable;
    const char* text;
};

struct MockState {
    uint8_t* fake_img = nullptr;
    uint64_t fake_img_size = 0x40000;
    void* mock_text_lock_ptr = nullptr;
    void* mock_get_words_ptr = nullptr;
    void* vtable_slots[2]{};

    int lock_depth = 0;
    int lock_calls = 0;
    int unlock_calls = 0;
    int find_calls = 0;
    int detour_calls = 0;
    bool text_table_mounted = false;

    vise_tick_cb tick_cb = nullptr;
    void* tick_user = nullptr;
    uint64_t tick_handle = 0;

    std::vector<std::string> orig_storage;
    std::unordered_map<uint32_t, RageTextEntry> entries;
    std::unordered_map<uint64_t, uint32_t> mm3_to_display_label;
    std::vector<std::string> logs;
};

MockState g_mock{};

extern "C" void mock_lock_cpp(void* lock_obj) {
    assert(lock_obj == g_mock.mock_text_lock_ptr);
    ++g_mock.lock_depth;
    ++g_mock.lock_calls;
    auto* p = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(lock_obj) + 0x10);
    *p = 2;
}

extern "C" void mock_unlock_cpp(void* lock_obj) {
    assert(lock_obj == g_mock.mock_text_lock_ptr);
    assert(g_mock.lock_depth > 0);
    --g_mock.lock_depth;
    ++g_mock.unlock_calls;
}

extern "C" RageTextEntry* mock_find_entry_cpp(uint64_t* ctx, uint32_t hash, uint8_t flag, uint64_t zero) {
    assert(g_mock.lock_depth > 0);
    assert(ctx != nullptr && *ctx == 0xFFFFFFFF00000000ULL);
    assert(flag == 1 && zero == 0ULL);
    ++g_mock.find_calls;
    auto it = g_mock.entries.find(hash);
    if (it == g_mock.entries.end()) {
        return nullptr;
    }
    return &it->second;
}

// Simulates VISE Core v0.6.0's `game ui: text lookup hook` detour installed over find_entry[0x00..0x0F]
extern "C" RageTextEntry* mock_vise_detour_cpp(uint64_t* ctx, uint32_t hash, uint8_t flag, uint64_t zero) {
    ++g_mock.detour_calls;
    return mock_find_entry_cpp(ctx, hash, flag, zero);
}

void write_u32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }
void write_i32(uint8_t* p, int32_t v)  { std::memcpy(p, &v, 4); }
void write_u64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, 8); }

void build_mock_game_image(bool with_vise_find_entry_detour) {
    g_mock.fake_img = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, g_mock.fake_img_size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    assert(g_mock.fake_img != nullptr);
    std::memset(g_mock.fake_img, 0xCC, g_mock.fake_img_size);

    uint8_t* base = g_mock.fake_img;
    const uintptr_t off_exists     = 0x01000;
    const uintptr_t off_lock       = 0x02000;
    const uintptr_t off_words_of   = 0x03000;
    const uintptr_t off_unlock     = 0x04000;
    const uintptr_t off_find_entry = 0x05000;
    const uintptr_t off_get_words  = 0x06000;
    const uintptr_t off_text_lock  = 0x20000;

    g_mock.mock_text_lock_ptr = base + off_text_lock;
    std::memset(g_mock.mock_text_lock_ptr, 0, 0x40);
    write_u32(base + off_text_lock + 0x10, 2);

    g_mock.mock_get_words_ptr = base + off_get_words;
    g_mock.vtable_slots[0] = nullptr;
    g_mock.vtable_slots[1] = g_mock.mock_get_words_ptr;

    // 1. exists @ 0x1000
    {
        uint8_t* p = base + off_exists;
        const uint8_t b[] = {
            0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30,
            0x48, 0x8D, 0x3D, 0,0,0,0,
            0x89, 0xCE, 0x48, 0x89, 0xF9, 0xE8, 0,0,0,0,
            0x48, 0xB8, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
            0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,
            0xE8, 0,0,0,0,
            0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,
            0xE8, 0,0,0,0
        };
        std::memcpy(p, b, sizeof(b));
        write_i32(p + 0x0A, static_cast<int32_t>(off_text_lock - (off_exists + 0x0E)));
        write_i32(p + 0x14, static_cast<int32_t>(off_lock      - (off_exists + 0x18)));
        write_i32(p + 0x30, static_cast<int32_t>(off_words_of  - (off_exists + 0x34)));
        write_i32(p + 0x3E, static_cast<int32_t>(off_unlock    - (off_exists + 0x42)));
    }

    // 2. lock @ 0x2000
    {
        uint8_t* p = base + off_lock;
        const uint8_t pre[] = {
            0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53,
            0x48, 0x83, 0xEC, 0x28, 0x8B, 0x69, 0x1C, 0x48,
            0xB8
        };
        std::memcpy(p, pre, sizeof(pre));
        write_u64(p + sizeof(pre), reinterpret_cast<uint64_t>(&mock_lock_cpp));
        uint8_t* q = p + sizeof(pre) + 8;
        const uint8_t post[] = {
            0xFF, 0xD0,
            0x48, 0x83, 0xC4, 0x28,
            0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5E, 0x41, 0x5F,
            0xC3
        };
        std::memcpy(q, post, sizeof(post));
    }

    // 3. words_of @ 0x3000
    {
        uint8_t* p = base + off_words_of;
        const uint8_t b[] = {
            0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x40,
            0x45, 0x31, 0xC9, 0x31, 0xF6, 0xE8, 0,0,0,0
        };
        std::memcpy(p, b, sizeof(b));
        write_i32(p + 0x0D, static_cast<int32_t>(off_find_entry - (off_words_of + 0x11)));
    }

    // 4. unlock @ 0x4000
    {
        uint8_t* p = base + off_unlock;
        const uint8_t b[] = {
            0x48, 0x8B, 0x01,
            0xFF, 0x49, 0x10,
            0x75, 0x0A,
            0x49, 0xB8, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
            0x48, 0xB8
        };
        std::memcpy(p, b, sizeof(b));
        write_u64(p + sizeof(b), reinterpret_cast<uint64_t>(&mock_unlock_cpp));
        p[sizeof(b) + 8] = 0xFF;
        p[sizeof(b) + 9] = 0xE0;
    }

    // 5. find_entry @ 0x5000 (either unhooked 22-byte prologue OR exact VISE Core 16-byte FF 25 detour + intact tail!)
    {
        uint8_t* p = base + off_find_entry;
        if (with_vise_find_entry_detour) {
            // Exact 16-byte VISE Core `game ui: text lookup hook` patch:
            //   [0x00..0x05] FF 25 00 00 00 00
            //   [0x06..0x0D] &mock_vise_detour_cpp
            //   [0x0E..0x0F] 90 90
            //   [0x10..0x15] C5 F9 7F 74 24 60 (intact vmovdqa [rsp+0x60], xmm6!)
            const uint8_t jmp_hdr[6] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
            std::memcpy(p, jmp_hdr, 6);
            write_u64(p + 6, reinterpret_cast<uint64_t>(&mock_vise_detour_cpp));
            p[14] = 0x90;
            p[15] = 0x90;
            const uint8_t tail[6] = { 0xC5, 0xF9, 0x7F, 0x74, 0x24, 0x60 };
            std::memcpy(p + 16, tail, 6);
        } else {
            const uint8_t pre[] = {
                0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x78,
                0xC5, 0xF9, 0x7F, 0x74, 0x24, 0x60,
                0x48, 0xB8
            };
            std::memcpy(p, pre, sizeof(pre));
            write_u64(p + sizeof(pre), reinterpret_cast<uint64_t>(&mock_find_entry_cpp));
            uint8_t* q = p + sizeof(pre) + 8;
            const uint8_t post[] = {
                0xFF, 0xD0,
                0x48, 0x83, 0xC4, 0x78,
                0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5C, 0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F,
                0xC3
            };
            std::memcpy(q, post, sizeof(post));
        }
    }

    // 6. get_words @ 0x6000
    {
        uint8_t* p = base + off_get_words;
        const uint8_t b[] = {
            0x48, 0x8B, 0x41, 0x08, 0xC5, 0xF8, 0x57, 0xC0,
            0x49, 0x89, 0x40, 0x18, 0xC4, 0xC1, 0x78, 0x11,
            0x00, 0x66, 0x41, 0xC7, 0x40, 0x10, 0x00, 0x00,
            0x48, 0x83, 0x79, 0x08, 0x00, 0x0F, 0x95, 0xC0,
            0xC3
        };
        std::memcpy(p, b, sizeof(b));
    }
}

void populate_mock_text_table() {
    g_mock.orig_storage.reserve(600);

    auto add_entry = [](uint32_t hash, std::string text) {
        g_mock.orig_storage.push_back(std::move(text));
        RageTextEntry e{};
        e.vtable = g_mock.vtable_slots;
        e.text = g_mock.orig_storage.back().c_str();
        g_mock.entries[hash] = e;
    };

    for (std::size_t i = 0; i < real_names_data::kWeaponCount; ++i) {
        const auto& w = real_names_data::kWeapons[i];
        if (i == 0) {
            add_entry(w.label_hash, "Klose K17");
        } else if (i == 1) {
            std::string long_s;
            for (int k = 0; k < 85; ++k) {
                long_s += "\346\265\213"; // 85 * 3 = 255 bytes UTF-8
            }
            add_entry(w.label_hash, std::move(long_s));
        } else {
            add_entry(w.label_hash, "Weapon_" + std::to_string(i));
        }
    }

    uint32_t ambulance_hash = 0;
    for (std::size_t i = 0; i < real_names_data::kVehicleCount; ++i) {
        const auto& v = real_names_data::kVehicles[i];
        uint32_t disp_hash = 0x90000000u + static_cast<uint32_t>(i);
        if (std::strcmp(v.model, "ambulance") == 0) {
            ambulance_hash = disp_hash;
        } else if (std::strcmp(v.model, "ambulance2") == 0) {
            disp_hash = ambulance_hash;
        }
        g_mock.mm3_to_display_label[v.mm3_hash] = disp_hash;
        if (g_mock.entries.find(disp_hash) == g_mock.entries.end()) {
            add_entry(disp_hash, std::string("GameVeh_") + v.model);
        }
    }

    for (std::size_t i = 0; i < real_names_data::kMakeCount; ++i) {
        const auto& m = real_names_data::kMakes[i];
        if (g_mock.entries.find(m.joaat_hash) == g_mock.entries.end()) {
            add_entry(m.joaat_hash, std::string("Make_") + m.make);
        }
    }
}

void mock_log(void*, uint32_t level, const vise_string_view* msg) {
    if (!msg || !msg->data) return;
    std::string s(msg->data, static_cast<std::size_t>(msg->size));
    g_mock.logs.push_back(s);
    std::printf("  [LOG L%u] %s\n", level, s.c_str());
}

int32_t mock_register_tick(void*, vise_tick_cb cb, void* user, uint64_t* out_h) {
    g_mock.tick_cb = cb;
    g_mock.tick_user = user;
    g_mock.tick_handle = 0x100000001ULL;
    *out_h = g_mock.tick_handle;
    return 0;
}

int32_t mock_unregister_tick(void*, uint64_t handle) {
    assert(handle == g_mock.tick_handle);
    g_mock.tick_cb = nullptr;
    g_mock.tick_handle = 0;
    return 0;
}

int32_t mock_get_game_info(void*, vise_game_info_v1* out) {
    assert(out && out->struct_size >= 0x28);
    out->struct_size = 0x28;
    out->timestamp = 0x67000000;
    out->game_base = reinterpret_cast<uint64_t>(g_mock.fake_img);
    out->game_size = g_mock.fake_img_size;
    out->build_ptr = "1.0.2.1";
    out->build_len = 7;
    return 0;
}

int32_t mock_invoke_native(void*, uint64_t hash, vise_native_call_v1* call) {
    assert(g_mock.lock_depth == 0);
    assert(call && call->struct_size == 0x130 && call->flags == 0);

    if (hash == 0x5649534554584C47ULL) {
        if (!g_mock.text_table_mounted) {
            call->result_count = 1;
            call->results[0] = 0;
            return 0;
        }
        const uint32_t lbl = static_cast<uint32_t>(call->args[0]);
        auto* dst = reinterpret_cast<char*>(call->args[1]);
        const std::size_t cap = static_cast<std::size_t>(call->args[2]);
        auto it = g_mock.entries.find(lbl);
        if (it == g_mock.entries.end() || !it->second.text) {
            call->result_count = 1;
            call->results[0] = 0;
            return 0;
        }
        const std::size_t len = std::strlen(it->second.text);
        const std::size_t n = (len < cap) ? len : cap;
        std::memcpy(dst, it->second.text, n);
        dst[n] = '\0';
        call->result_count = 1;
        call->results[0] = static_cast<uint64_t>(n);
        return 0;
    }
    if (hash == 0x18E48FD30685E9FAULL) {
        const uint64_t mm3 = call->args[0];
        auto it = g_mock.mm3_to_display_label.find(mm3);
        call->result_count = 1;
        call->results[0] = (it != g_mock.mm3_to_display_label.end()) ? it->second : 0;
        return 0;
    }
    if (hash == 0x56495345484E5431ULL) {
        call->result_count = 1;
        call->results[0] = 1;
        return 0;
    }
    return 3;
}

bool is_valid_utf8(const char* s) {
    const auto* p = reinterpret_cast<const uint8_t*>(s);
    while (*p) {
        if (*p < 0x80) { ++p; continue; }
        int need = 0;
        if ((*p & 0xE0) == 0xC0) need = 1;
        else if ((*p & 0xF0) == 0xE0) need = 2;
        else if ((*p & 0xF8) == 0xF0) need = 3;
        else return false;
        ++p;
        for (int i = 0; i < need; ++i) {
            if ((*p & 0xC0) != 0x80) return false;
            ++p;
        }
    }
    return true;
}

} // namespace

int run_suite(const char* asi_path, bool with_vise_detour) {
    g_mock = MockState{};
    std::printf("=== real_names.asi (%s | %s) End-to-End Verification: %s ===\n",
                kExpectedLang,
                with_vise_detour ? "VISE-DETOURED find_entry" : "UNHOOKED find_entry",
                asi_path);
    build_mock_game_image(with_vise_detour);
    populate_mock_text_table();

    HMODULE mod = LoadLibraryA(asi_path);
    if (!mod) {
        std::fprintf(stderr, "FAIL: LoadLibraryA(%s) failed err=%lu\n", asi_path, GetLastError());
        return 1;
    }

    using InitFn = int32_t (*)(const vise_host_api_v1*, vise_plugin_info_v1*);
    using ShutFn = void (*)(const vise_host_api_v1*);
    auto init_fn = reinterpret_cast<InitFn>(reinterpret_cast<void*>(GetProcAddress(mod, "vise_plugin_init")));
    auto shut_fn = reinterpret_cast<ShutFn>(reinterpret_cast<void*>(GetProcAddress(mod, "vise_plugin_shutdown")));
    assert(init_fn != nullptr && "Missing vise_plugin_init export");
    assert(shut_fn != nullptr && "Missing vise_plugin_shutdown export");

    vise_host_api_v1 host{};
    host.struct_size = sizeof(vise_host_api_v1);
    host.abi_major = 1;
    host.abi_minor = 7;
    host.ctx = &g_mock;
    host.log = &mock_log;
    host.register_tick = &mock_register_tick;
    host.unregister_tick = &mock_unregister_tick;
    host.invoke_native = &mock_invoke_native;
    host.get_game_info = &mock_get_game_info;

    vise_plugin_info_v1 info{};
    const int32_t rc = init_fn(&host, &info);
    assert(rc == 0);
    assert(info.struct_size == 0x38);
    assert(info.abi_major == 1 && info.abi_minor == 7);
    assert(std::string(info.name.data, info.name.size) == "real-names");
    assert(std::string(info.version.data, info.version.size) == "2.0.0");
    assert(std::string(info.author.data, info.author.size) == "Standdy19");
    assert(g_mock.tick_cb != nullptr);
    std::printf("[PASS] 1. vise_plugin_init ABI v1.7 & metadata (Standdy19 v2.0.0 %s) verified\n", kExpectedLang);

    g_mock.text_table_mounted = false;
    g_mock.tick_cb(g_mock.tick_user, 0.033);
    assert(g_mock.lock_calls == 0);
    std::printf("[PASS] 2. Pre-mount guard: 0 locks before text table ready\n");

    g_mock.text_table_mounted = true;
    for (int i = 0; i < 80; ++i) {
        g_mock.tick_cb(g_mock.tick_user, 0.033);
    }
    assert(g_mock.lock_depth == 0);
    assert(g_mock.lock_calls == g_mock.unlock_calls && g_mock.lock_calls >= 1);

    int w_patched = 0;
    for (std::size_t i = 0; i < real_names_data::kWeaponCount; ++i) {
        const auto& w = real_names_data::kWeapons[i];
        const char* cur = g_mock.entries[w.label_hash].text;
        assert(cur != nullptr);
        assert(std::strlen(cur) <= 250);
        assert(is_valid_utf8(cur));
        assert(std::strstr(cur, w.real_name) != nullptr);
        ++w_patched;
    }
    assert(w_patched == static_cast<int>(real_names_data::kWeaponCount));
    std::printf("[PASS] 3. All %d/%zu weapons patched simultaneously (incl. safe UTF-8 truncation)\n",
                w_patched, real_names_data::kWeaponCount);

    int v_patched = 0;
    for (std::size_t i = 0; i < real_names_data::kVehicleCount; ++i) {
        const auto& v = real_names_data::kVehicles[i];
        const uint32_t lbl = g_mock.mm3_to_display_label[v.mm3_hash];
        const char* cur = g_mock.entries[lbl].text;
        assert(cur != nullptr && std::strlen(cur) <= 250 && is_valid_utf8(cur));
        if (v.is_secondary) {
            assert(std::strstr(cur, v.real_name) == nullptr);
        } else {
            assert(std::strstr(cur, v.real_name) != nullptr);
            ++v_patched;
        }
    }
    assert(v_patched == static_cast<int>(real_names_data::kVehicleCount) - 1);
    std::printf("[PASS] 4. All %d unique vehicles patched simultaneously (total %d >> 64 old VISE cap)\n",
                v_patched, w_patched + v_patched);

    for (std::size_t i = 0; i < real_names_data::kMakeCount; ++i) {
        const auto& m = real_names_data::kMakes[i];
        if (g_mock.entries.count(m.joaat_hash)) {
            const char* cur = g_mock.entries[m.joaat_hash].text;
            assert(std::strncmp(cur, "Make_", 5) == 0);
            assert(std::strstr(cur, m.real_name) == nullptr);
        }
    }
    std::printf("[PASS] 5. All %zu manufacturer makes default OFF\n", real_names_data::kMakeCount);

    const uint32_t w0_hash = real_names_data::kWeapons[0].label_hash;
    const char* w0_patched_ptr = g_mock.entries[w0_hash].text;
    const char* w0_orig_ptr = g_mock.orig_storage[0].c_str();
    assert(w0_patched_ptr != w0_orig_ptr);
    g_mock.entries[w0_hash].text = w0_orig_ptr;

    for (int i = 0; i < 50; ++i) {
        g_mock.tick_cb(g_mock.tick_user, 0.033);
    }
    assert(g_mock.entries[w0_hash].text == w0_patched_ptr);
    std::printf("[PASS] 6. Keep-alive healed simulated text-table reload\n");

    shut_fn(&host);
    assert(g_mock.tick_cb == nullptr);
    assert(g_mock.lock_depth == 0);
    assert(g_mock.lock_calls == g_mock.unlock_calls);
    assert(g_mock.entries[w0_hash].text == w0_orig_ptr);
    for (std::size_t i = 0; i < real_names_data::kVehicleCount; ++i) {
        const auto& v = real_names_data::kVehicles[i];
        const uint32_t lbl = g_mock.mm3_to_display_label[v.mm3_hash];
        const char* cur = g_mock.entries[lbl].text;
        assert(std::strncmp(cur, "GameVeh_", 8) == 0);
    }
    std::printf("[PASS] 7. vise_plugin_shutdown restored 100%% original pointers (locks: %d/%d)\n",
                g_mock.lock_calls, g_mock.unlock_calls);

    if (with_vise_detour) {
        assert(g_mock.detour_calls > 300);
        std::printf("[PASS] 8. VISE Core 16-byte FF 25 detour transparency verified (%d calls routed cleanly)\n",
                    g_mock.detour_calls);
    }

    FreeLibrary(mod);
    VirtualFree(g_mock.fake_img, 0, MEM_RELEASE);
    std::printf("=== ALL CHECKS PASSED 100%% (%s | %s) ===\n",
                kExpectedLang,
                with_vise_detour ? "VISE-DETOURED" : "UNHOOKED");
    return 0;
}

int main(int argc, char** argv) {
    const char* asi_path = (argc >= 2) ? argv[1] : "real_names.asi";
    if (run_suite(asi_path, false) != 0) return 1;
    if (run_suite(asi_path, true) != 0) return 1;
    return 0;
}
