// GTA VI Real-World Weapon & Vehicle Names — Standalone VISE C++20 Plugin (real_names.asi)
// Author: Standdy19 | Version: 2.0.0 | License: MIT
//
// Features:
//   - Unlimited in-memory localized text table overrides (all 59 weapons + 278 vehicles simultaneously
//     active in GTA VI's memory text table, completely bypassing VISE's 64-slot _SET_TEXT_LABEL cap).
//   - Instant 1st-entry vehicle HUD display AND instant in-game phone vehicle scanner / dealership
//     app display BEFORE ever entering or spawning the vehicle.
//   - Zero entity polling, zero LRU eviction, zero external runtime DLL dependencies.
//   - Hotkeys (active only when game window is foreground):
//       Ctrl+F11       : Toggle all real-world name annotations ON / OFF (instant clean restore)
//       Ctrl+Shift+F11 : Toggle optional 82 manufacturer/brand dual-tags ON / OFF (default OFF)
//
// Build Editions:
//   - Default            : Simplified Chinese (zh-CN) -> includes real_names_data_zh.hpp
//   - -DREAL_NAMES_LANG_EN=1 : English (en-US)        -> includes real_names_data_en.hpp

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if defined(REAL_NAMES_LANG_EN) && (REAL_NAMES_LANG_EN != 0)
#include "real_names_data_en.hpp"
#else
#include "real_names_data_zh.hpp"
#endif

namespace {

// ---------------------------------------------------------------------------
// 1. VISE Core ABI v1.7 Definitions (binary-verified against VISE v0.6.0)
// ---------------------------------------------------------------------------
constexpr int32_t VISE_OK                = 0;
constexpr int32_t VISE_ERR_INVALID_ARG   = 1;
constexpr int32_t VISE_ERR_ABI_MISMATCH  = 2;
constexpr int32_t VISE_ERR_NOT_SUPPORTED = 3;

constexpr uint32_t VISE_LOG_INFO  = 2;
constexpr uint32_t VISE_LOG_WARN  = 3;
constexpr uint32_t VISE_LOG_ERROR = 4;

constexpr uint64_t HASH_VISE_GET_TEXT_LABEL = 0x5649534554584C47ULL; // "VISETXLG"
constexpr uint64_t HASH_VISE_SHOW_HINT      = 0x56495345484E5431ULL; // "VISEHNT1"
constexpr uint64_t HASH_GET_DISPLAY_NAME    = 0x18E48FD30685E9FAULL; // VEHICLE::GET_DISPLAY_NAME_FROM_VEHICLE_MODEL
constexpr uint32_t HASH_PROBE_WEAPON        = 0x5875B5DCu;           // Klose K17 (Glock 17)

constexpr std::size_t kMaxLabelBytes   = 250;
constexpr double kInitRetryIntervalS   = 2.5;
constexpr double kKeepAliveIntervalS   = 1.5;
constexpr int kMaxPostReadyRetries     = 4;
constexpr std::size_t kReadyWeaponMin  = 20;
constexpr std::size_t kReadyVehicleMin = 100;
constexpr float kHintSeconds           = 3.0f;

#if defined(REAL_NAMES_LANG_EN) && (REAL_NAMES_LANG_EN != 0)
constexpr const char* kEditionTag     = "EN";
constexpr const char* kHintEnabledOn  = "Real-World Names: ON (59 Weapons + 278 Vehicles)";
constexpr const char* kHintEnabledOff = "Real-World Names: OFF (Original Names Restored)";
constexpr const char* kHintMakesOn    = "Real-World Names: Brand Tags ON";
constexpr const char* kHintMakesOff   = "Real-World Names: Brand Tags OFF (Model Names Only)";
#else
constexpr const char* kEditionTag     = "ZH";
// "真实原型标注：已开启（全量枪车秒显）"
constexpr const char* kHintEnabledOn  = "\347\234\237\345\256\236\345\216\237\345\236\213\346\240\207\346\263\250\357\274\232\345\267\262\345\274\200\345\220\257\357\274\210\345\205\250\351\207\217\346\236\252\350\275\246\347\247\222\346\230\276\357\274\211";
// "真实原型标注：已关闭（已恢复原版名称）"
constexpr const char* kHintEnabledOff = "\347\234\237\345\256\236\345\216\237\345\236\213\346\240\207\346\263\250\357\274\232\345\267\262\345\205\263\351\227\255\357\274\210\345\267\262\346\201\242\345\244\215\345\216\237\347\211\210\345\220\215\347\247\260\357\274\211";
// "真实原型标注：已开启厂商名双标"
constexpr const char* kHintMakesOn    = "\347\234\237\345\256\236\345\216\237\345\236\213\346\240\207\346\263\250\357\274\232\345\267\262\345\274\200\345\220\257\345\216\202\345\225\206\345\220\215\345\217\214\346\240\207";
// "真实原型标注：已关闭厂商名双标（仅显示车型）"
constexpr const char* kHintMakesOff   = "\347\234\237\345\256\236\345\216\237\345\236\213\346\240\207\346\263\250\357\274\232\345\267\262\345\205\263\351\227\255\345\216\202\345\225\206\345\220\215\345\217\214\346\240\207\357\274\210\344\273\205\346\230\276\347\244\272\350\275\246\345\236\213\357\274\211";
#endif

struct vise_string_view {
    const char* data;
    uint64_t size;
};
static_assert(sizeof(vise_string_view) == 0x10);

struct vise_plugin_info_v1 {
    uint32_t struct_size;
    uint16_t abi_major;
    uint16_t abi_minor;
    vise_string_view name;
    vise_string_view version;
    vise_string_view author;
};
static_assert(sizeof(vise_plugin_info_v1) == 0x38);

struct vise_game_info_v1 {
    uint32_t struct_size;
    uint32_t timestamp;
    uint64_t game_base;
    uint64_t game_size;
    const char* build_ptr;
    uint64_t build_len;
};
static_assert(sizeof(vise_game_info_v1) == 0x28);

struct vise_native_call_v1 {
    uint32_t struct_size;
    uint32_t arg_count;
    uint32_t result_count;
    uint32_t flags;
    uint64_t args[32];
    uint64_t results[4];
};
static_assert(sizeof(vise_native_call_v1) == 0x130);
static_assert(offsetof(vise_native_call_v1, args) == 0x10);
static_assert(offsetof(vise_native_call_v1, results) == 0x110);

using vise_tick_cb = void (*)(void* user, double dt_seconds);

struct vise_host_api_v1 {
    uint32_t struct_size;                                                                  // +0x00
    uint16_t abi_major;                                                                    // +0x04
    uint16_t abi_minor;                                                                    // +0x06
    void* ctx;                                                                             // +0x08
    void (*log)(void* ctx, uint32_t level, const vise_string_view* msg);                   // +0x10
    int32_t (*register_tick)(void* ctx, vise_tick_cb cb, void* user, uint64_t* out_h);     // +0x18
    int32_t (*unregister_tick)(void* ctx, uint64_t handle);                                // +0x20
    void* reserved_28;                                                                     // +0x28
    void* reserved_30;                                                                     // +0x30
    void* reserved_38;                                                                     // +0x38
    int32_t (*invoke_native)(void* ctx, uint64_t hash, vise_native_call_v1* call);         // +0x40
    void* reserved_48;                                                                     // +0x48
    void* reserved_50;                                                                     // +0x50
    void* reserved_58;                                                                     // +0x58
    int32_t (*get_game_info)(void* ctx, vise_game_info_v1* out);                           // +0x60
};
static_assert(offsetof(vise_host_api_v1, log) == 0x10);
static_assert(offsetof(vise_host_api_v1, register_tick) == 0x18);
static_assert(offsetof(vise_host_api_v1, unregister_tick) == 0x20);
static_assert(offsetof(vise_host_api_v1, invoke_native) == 0x40);
static_assert(offsetof(vise_host_api_v1, get_game_info) == 0x60);

// ---------------------------------------------------------------------------
// 2. GTA VI 1.0.2.1 In-Memory Text Table Hooks (matches VISE profile 1.0.2.1)
// ---------------------------------------------------------------------------
struct RageTextEntry {
    void** vtable;     // +0x00: vtable[1] MUST == get_words
    const char* text;  // +0x08: NUL-terminated UTF-8 string pointer
};

using RageLockFn      = void (*)(void* text_lock);
using RageUnlockFn    = void (*)(void* text_lock);
using RageFindEntryFn = RageTextEntry* (*)(uint64_t* ctx, uint32_t hash, uint8_t flag, uint64_t zero);

struct TextTableHooks {
    uintptr_t game_base           = 0;
    uint64_t game_size            = 0;
    void* text_lock               = nullptr;
    RageLockFn lock_fn            = nullptr;
    RageUnlockFn unlock_fn        = nullptr;
    RageFindEntryFn find_entry_fn = nullptr;
    void* get_words_fn            = nullptr;
    bool ready                    = false;
};

// ---------------------------------------------------------------------------
// 3. Immutable Chunked String Arena (pointers NEVER relocate or dangle)
// ---------------------------------------------------------------------------
class StringArena {
public:
    const char* alloc_copy(std::string_view sv) {
        const std::size_t need = sv.size() + 1;
        if (need > kChunkSize) {
            return nullptr;
        }
        if (chunks_.empty() || (kChunkSize - used_) < need) {
            chunks_.emplace_back();
            used_ = 0;
        }
        char* dst = chunks_.back().data() + used_;
        if (!sv.empty()) {
            std::memcpy(dst, sv.data(), sv.size());
        }
        dst[sv.size()] = '\0';
        used_ += need;
        return dst;
    }

private:
    static constexpr std::size_t kChunkSize = 65536;
    std::list<std::array<char, kChunkSize>> chunks_;
    std::size_t used_ = 0;
};

// ---------------------------------------------------------------------------
// 4. Safe Memory Validation & AOB Pattern Scanner
// ---------------------------------------------------------------------------
bool is_in_range(uintptr_t addr, uint64_t len, uintptr_t base, uint64_t size) {
    if (base == 0 || size == 0 || addr < base) {
        return false;
    }
    const uint64_t off = static_cast<uint64_t>(addr - base);
    return off <= size && len <= (size - off);
}

bool is_committed_protect(DWORD state, DWORD protect, bool require_exec) {
    if (state != MEM_COMMIT) {
        return false;
    }
    if ((protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
        return false;
    }
    if (require_exec) {
        return (protect & 0xF0u) != 0;
    }
    return (protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                       PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool is_memory_accessible(uintptr_t addr, std::size_t len, bool require_exec) {
    if (addr == 0 || len == 0) {
        return false;
    }
    uintptr_t cur = addr;
    const uintptr_t end = addr + len;
    if (end < addr) {
        return false;
    }
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi)) == 0) {
            return false;
        }
        if (!is_committed_protect(mbi.State, mbi.Protect, require_exec)) {
            return false;
        }
        const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (region_end <= cur) {
            return false;
        }
        cur = region_end;
    }
    return true;
}

struct PatternByte {
    uint8_t value;
    bool masked;
};

bool match_pattern_at(const uint8_t* ptr, const PatternByte* pat, std::size_t pat_len) {
    for (std::size_t i = 0; i < pat_len; ++i) {
        if (pat[i].masked && ptr[i] != pat[i].value) {
            return false;
        }
    }
    return true;
}

uintptr_t scan_exec_pattern_unique(uintptr_t base, uint64_t size, const PatternByte* pat, std::size_t pat_len) {
    if (base == 0 || size < pat_len || pat_len == 0) {
        return 0;
    }
    const uintptr_t img_end = base + static_cast<uintptr_t>(size);
    uintptr_t cur = base;
    uintptr_t found = 0;
    int match_count = 0;

    while (cur < img_end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi)) == 0) {
            break;
        }
        const uintptr_t reg_start = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t reg_end = reg_start + mbi.RegionSize;
        if (reg_end <= cur) {
            break;
        }
        const uintptr_t seg_start = (cur > base) ? cur : base;
        const uintptr_t seg_end = (reg_end < img_end) ? reg_end : img_end;

        if (seg_end > seg_start &&
            (seg_end - seg_start) >= pat_len &&
            is_committed_protect(mbi.State, mbi.Protect, true)) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(seg_start);
            const std::size_t limit = static_cast<std::size_t>(seg_end - seg_start) - pat_len + 1;
            const uint8_t first = pat[0].value;
            for (std::size_t i = 0; i < limit; ++i) {
                if (pat[0].masked && bytes[i] != first) {
                    continue;
                }
                if (match_pattern_at(bytes + i, pat, pat_len)) {
                    found = seg_start + i;
                    ++match_count;
                    if (match_count > 1) {
                        return 0;
                    }
                }
            }
        }
        cur = reg_end;
    }
    return (match_count == 1) ? found : 0;
}

uintptr_t resolve_rel32(uintptr_t anchor, std::size_t disp_offset, uintptr_t base, uint64_t size) {
    if (!is_in_range(anchor + disp_offset, 4, base, size)) {
        return 0;
    }
    if (!is_memory_accessible(anchor + disp_offset, 4, false)) {
        return 0;
    }
    int32_t disp = 0;
    std::memcpy(&disp, reinterpret_cast<const void*>(anchor + disp_offset), sizeof(disp));
    const uintptr_t next_rip = anchor + disp_offset + 4;
    return static_cast<uintptr_t>(static_cast<int64_t>(next_rip) + static_cast<int64_t>(disp));
}

bool verify_expect(uintptr_t addr, const PatternByte* pat, std::size_t pat_len, uintptr_t base, uint64_t size) {
    if (!is_in_range(addr, pat_len, base, size)) {
        return false;
    }
    if (!is_memory_accessible(addr, pat_len, true)) {
        return false;
    }
    return match_pattern_at(reinterpret_cast<const uint8_t*>(addr), pat, pat_len);
}

// Exact 7 patterns from VISE profile 1.0.2.1.json -> hooks.text_labels.locate
constexpr PatternByte kPatExists[] = {
    {0x56, true}, {0x57, true}, {0x53, true}, {0x48, true}, {0x83, true}, {0xEC, true}, {0x30, true},
    {0x48, true}, {0x8D, true}, {0x3D, true},
    {0x00, false}, {0x00, false}, {0x00, false}, {0x00, false},
    {0x89, true}, {0xCE, true}, {0x48, true}, {0x89, true}, {0xF9, true}, {0xE8, true},
    {0x00, false}, {0x00, false}, {0x00, false}, {0x00, false},
    {0x48, true}, {0xB8, true}, {0x00, true}, {0x00, true}, {0x00, true}, {0x00, true},
    {0xFF, true}, {0xFF, true}, {0xFF, true}, {0xFF, true},
};

constexpr PatternByte kExpLock[] = {
    {0x41, true}, {0x57, true}, {0x41, true}, {0x56, true}, {0x56, true}, {0x57, true}, {0x55, true}, {0x53, true},
    {0x48, true}, {0x83, true}, {0xEC, true}, {0x28, true}, {0x8B, true}, {0x69, true}, {0x1C, true}, {0x48, true},
};

constexpr PatternByte kExpWordsOf[] = {
    {0x56, true}, {0x57, true}, {0x53, true}, {0x48, true}, {0x83, true}, {0xEC, true}, {0x40, true},
    {0x45, true}, {0x31, true}, {0xC9, true}, {0x31, true}, {0xF6, true}, {0xE8, true},
    {0x00, false}, {0x00, false}, {0x00, false}, {0x00, false},
};

constexpr PatternByte kExpUnlock[] = {
    {0x48, true}, {0x8B, true}, {0x01, true}, {0xFF, true}, {0x49, true}, {0x10, true}, {0x75, true},
    {0x00, false},
    {0x49, true}, {0xB8, true}, {0x00, true}, {0x00, true}, {0x00, true}, {0x00, true}, {0xFF, true}, {0xFF, true},
};

constexpr PatternByte kExpFindEntry[] = {
    {0x41, true}, {0x57, true}, {0x41, true}, {0x56, true}, {0x41, true}, {0x55, true}, {0x41, true}, {0x54, true},
    {0x56, true}, {0x57, true}, {0x55, true}, {0x53, true}, {0x48, true}, {0x83, true}, {0xEC, true}, {0x78, true},
    {0xC5, true}, {0xF9, true}, {0x7F, true}, {0x74, true}, {0x24, true}, {0x60, true},
};

// Tail bytes at find_entry + 0x10 (vmovdqa [rsp+0x60], xmm6), preserved intact when VISE Core
// installs its 16-byte `game ui: text lookup hook` detour (FF 25 00 00 00 00 <abs64> 90 90) at +0x00..+0x0F.
constexpr PatternByte kExpFindEntryTail10[] = {
    {0xC5, true}, {0xF9, true}, {0x7F, true}, {0x74, true}, {0x24, true}, {0x60, true},
};

bool verify_find_entry_target(uintptr_t addr, uintptr_t base, uint64_t size, bool& out_detoured) {
    out_detoured = false;
    if (!is_in_range(addr, 22, base, size) || !is_memory_accessible(addr, 22, true)) {
        return false;
    }
    const auto* p = reinterpret_cast<const uint8_t*>(addr);
    // Case 1: Unhooked original 22-byte prologue
    if (match_pattern_at(p, kExpFindEntry, sizeof(kExpFindEntry) / sizeof(kExpFindEntry[0]))) {
        return true;
    }
    // Tail bytes at +0x10..+0x15 must still match original vmovdqa [rsp+0x60], xmm6
    if (!match_pattern_at(p + 0x10, kExpFindEntryTail10, sizeof(kExpFindEntryTail10) / sizeof(kExpFindEntryTail10[0]))) {
        return false;
    }
    // Case 2: VISE Core 14/16-byte absolute detour (FF 25 00 00 00 00 <target64> [90 90])
    if (p[0] == 0xFF && p[1] == 0x25 && p[2] == 0x00 && p[3] == 0x00 && p[4] == 0x00 && p[5] == 0x00 &&
        p[14] == 0x90 && p[15] == 0x90) {
        uintptr_t target = 0;
        std::memcpy(&target, p + 6, sizeof(target));
        if (target != 0 && is_memory_accessible(target, 16, true)) {
            out_detoured = true;
            return true;
        }
        return false;
    }
    // Case 3: Standard 5-byte relative jump detour (E9 <rel32>)
    if (p[0] == 0xE9) {
        int32_t disp = 0;
        std::memcpy(&disp, p + 1, sizeof(disp));
        const uintptr_t target = static_cast<uintptr_t>(static_cast<int64_t>(addr + 5) + static_cast<int64_t>(disp));
        if (target != 0 && is_memory_accessible(target, 16, true)) {
            out_detoured = true;
            return true;
        }
    }
    return false;
}

constexpr PatternByte kPatGetWords[] = {
    {0x48, true}, {0x8B, true}, {0x41, true}, {0x08, true}, {0xC5, true}, {0xF8, true}, {0x57, true}, {0xC0, true},
    {0x49, true}, {0x89, true}, {0x40, true}, {0x18, true}, {0xC4, true}, {0xC1, true}, {0x78, true}, {0x11, true},
    {0x00, true}, {0x66, true}, {0x41, true}, {0xC7, true}, {0x40, true}, {0x10, true}, {0x00, true}, {0x00, true},
    {0x48, true}, {0x83, true}, {0x79, true}, {0x08, true}, {0x00, true}, {0x0F, true}, {0x95, true}, {0xC0, true},
    {0xC3, true},
};

// ---------------------------------------------------------------------------
// 5. UTF-8 Safe Byte Truncation & Dual-Tag Formatting
// ---------------------------------------------------------------------------
std::string utf8_truncate_bytes(std::string_view s, std::size_t max_bytes) {
    if (max_bytes == 0) {
        return {};
    }
    if (s.size() <= max_bytes) {
        return std::string(s);
    }
    std::size_t cut = max_bytes;
    while (cut > 0) {
        const auto next_b = static_cast<uint8_t>(s[cut]);
        if (next_b < 0x80u || next_b >= 0xC0u) {
            break;
        }
        --cut;
    }
    if (cut == 0) {
        return {};
    }
    std::size_t lead = cut - 1;
    while (lead > 0 && (cut - 1 - lead) < 3) {
        const auto b = static_cast<uint8_t>(s[lead]);
        if (b < 0x80u || b >= 0xC0u) {
            break;
        }
        --lead;
    }
    const auto lb = static_cast<uint8_t>(s[lead]);
    std::size_t need = 1;
    if (lb >= 0xF0u) {
        need = 4;
    } else if (lb >= 0xE0u) {
        need = 3;
    } else if (lb >= 0xC0u) {
        need = 2;
    }
    if (lead + need > cut) {
        cut = lead;
    }
    return std::string(s.substr(0, cut));
}

std::string build_dual_label(std::string_view orig, std::string_view real_name) {
    if (orig.empty() || real_name.empty()) {
        return {};
    }
    if (orig.find(real_name) != std::string_view::npos) {
        return {};
    }
    std::string suffix;
    suffix.reserve(real_name.size() + 3);
    suffix.append(" (");
    suffix.append(real_name);
    suffix.push_back(')');

    if (orig.size() + suffix.size() <= kMaxLabelBytes) {
        std::string out;
        out.reserve(orig.size() + suffix.size());
        out.append(orig);
        out.append(suffix);
        return out;
    }
    if (suffix.size() >= kMaxLabelBytes) {
        return {};
    }
    const std::size_t avail = kMaxLabelBytes - suffix.size();
    std::string out = utf8_truncate_bytes(orig, avail);
    if (out.empty()) {
        return {};
    }
    out.append(suffix);
    return out;
}

// ---------------------------------------------------------------------------
// 6. Unlimited Override State & Plugin Globals
// ---------------------------------------------------------------------------
enum class LabelKind : uint8_t {
    Weapon  = 0,
    Vehicle = 1,
    Make    = 2,
};

struct OverrideSlot {
    uint32_t label_hash     = 0;
    LabelKind kind          = LabelKind::Weapon;
    const char* orig_ptr    = nullptr;
    const char* patched_ptr = nullptr;
    bool active             = false;
};

struct PluginState {
    const vise_host_api_v1* host = nullptr;
    uint64_t tick_handle         = 0;
    DWORD game_thread_id         = 0;

    TextTableHooks hooks{};
    bool hooks_attempted = false;
    bool hooks_failed    = false;

    bool enabled           = true;
    bool makes_enabled     = false;
    bool initial_sync_done = false;
    bool text_table_ready  = false;
    bool summary_logged    = false;
    bool hint_ok           = true;
    bool prev_f11_down     = false;

    int post_ready_retries = 0;
    double retry_acc       = kInitRetryIntervalS;
    double keepalive_acc   = 0.0;

    std::array<uint32_t, real_names_data::kVehicleCount> veh_label_hashes{};
    std::array<bool, real_names_data::kVehicleCount> veh_queried{};

    StringArena arena{};
    std::vector<OverrideSlot> slots{};
    std::unordered_map<uint32_t, std::size_t> hash_to_slot{};
};

PluginState* g_state = nullptr;

// ---------------------------------------------------------------------------
// 7. Host Helpers (Log, Native Calls, Hint)
// ---------------------------------------------------------------------------
void host_log(const vise_host_api_v1* host, uint32_t level, std::string_view msg) {
    if (!host || host->struct_size < 0x18 || !host->log) {
        return;
    }
    vise_string_view sv{ msg.data(), static_cast<uint64_t>(msg.size()) };
    host->log(host->ctx, level, &sv);
}

void log_fmt(uint32_t level, const char* fmt, ...) {
    if (!g_state || !g_state->host) {
        return;
    }
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        const std::size_t len = (static_cast<std::size_t>(n) < sizeof(buf))
            ? static_cast<std::size_t>(n)
            : (sizeof(buf) - 1);
        host_log(g_state->host, level, std::string_view(buf, len));
    }
}

bool invoke_native_raw(uint64_t hash, vise_native_call_v1& call) {
    if (!g_state || !g_state->host || g_state->host->struct_size < 0x48 || !g_state->host->invoke_native) {
        return false;
    }
    call.struct_size  = sizeof(vise_native_call_v1);
    call.result_count = 0;
    call.flags        = 0;
    return g_state->host->invoke_native(g_state->host->ctx, hash, &call) == VISE_OK;
}

bool probe_text_table_via_native() {
    char probe_buf[64]{};
    vise_native_call_v1 call{};
    call.arg_count = 3;
    call.args[0]   = static_cast<uint64_t>(HASH_PROBE_WEAPON);
    call.args[1]   = reinterpret_cast<uint64_t>(probe_buf);
    call.args[2]   = static_cast<uint64_t>(sizeof(probe_buf) - 1);
    if (!invoke_native_raw(HASH_VISE_GET_TEXT_LABEL, call) || call.result_count < 1) {
        return false;
    }
    const int32_t n = static_cast<int32_t>(call.results[0] & 0xFFFFFFFFULL);
    return n > 0;
}

uint32_t query_vehicle_display_hash(uint64_t mm3_hash) {
    vise_native_call_v1 call{};
    call.arg_count = 1;
    call.args[0]   = mm3_hash;
    if (!invoke_native_raw(HASH_GET_DISPLAY_NAME, call) || call.result_count < 1) {
        return 0;
    }
    return static_cast<uint32_t>(call.results[0] & 0xFFFFFFFFULL);
}

void show_hint(std::string_view body) {
    if (!g_state || !g_state->hint_ok || body.empty() || body.size() >= 255) {
        return;
    }
    static const char kEmpty[] = "";
    char msg_buf[256]{};
    std::memcpy(msg_buf, body.data(), body.size());
    msg_buf[body.size()] = '\0';

    uint32_t dur_bits = 0;
    std::memcpy(&dur_bits, &kHintSeconds, sizeof(dur_bits));

    vise_native_call_v1 call{};
    call.arg_count = 7;
    call.args[0]   = reinterpret_cast<uint64_t>(kEmpty);
    call.args[1]   = reinterpret_cast<uint64_t>(msg_buf);
    call.args[2]   = static_cast<uint64_t>(dur_bits);
    call.args[3]   = 0;
    call.args[4]   = 0;
    call.args[5]   = 0;
    call.args[6]   = 0;
    if (!invoke_native_raw(HASH_VISE_SHOW_HINT, call)) {
        g_state->hint_ok = false;
    }
}

bool is_game_window_foreground() {
    HWND fg = GetForegroundWindow();
    if (!fg) {
        return false;
    }
    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg, &fg_pid);
    return fg_pid == GetCurrentProcessId();
}

// ---------------------------------------------------------------------------
// 8. Locate Text-Table Hooks & Direct In-Memory Patching
// ---------------------------------------------------------------------------
bool locate_text_table_hooks() {
    auto& st = *g_state;
    st.hooks_attempted = true;

    if (!st.host || st.host->struct_size < 0x68 || !st.host->get_game_info) {
        log_fmt(VISE_LOG_ERROR, "[real_names] host get_game_info unavailable");
        st.hooks_failed = true;
        return false;
    }

    vise_game_info_v1 gi{};
    gi.struct_size = sizeof(vise_game_info_v1);
    if (st.host->get_game_info(st.host->ctx, &gi) != VISE_OK || gi.game_base == 0 || gi.game_size == 0) {
        st.hooks_attempted = false;
        return false;
    }

    const uintptr_t base = static_cast<uintptr_t>(gi.game_base);
    const uint64_t size  = gi.game_size;

    const uintptr_t exists_addr = scan_exec_pattern_unique(base, size, kPatExists, sizeof(kPatExists) / sizeof(kPatExists[0]));
    if (exists_addr == 0) {
        log_fmt(VISE_LOG_ERROR, "[real_names] AOB scan failed: hooks.text_labels.exists not found uniquely");
        st.hooks_failed = true;
        return false;
    }

    const uintptr_t text_lock_addr = resolve_rel32(exists_addr, 0x0A, base, size);
    const uintptr_t lock_addr      = resolve_rel32(exists_addr, 0x14, base, size);
    const uintptr_t words_of_addr  = resolve_rel32(exists_addr, 0x30, base, size);
    const uintptr_t unlock_addr    = resolve_rel32(exists_addr, 0x3E, base, size);

    if (text_lock_addr == 0 || !is_in_range(text_lock_addr, 0x20, base, size) || !is_memory_accessible(text_lock_addr, 0x20, false)) {
        log_fmt(VISE_LOG_ERROR, "[real_names] AOB validation failed: text_lock out of range");
        st.hooks_failed = true;
        return false;
    }
    if (!verify_expect(lock_addr, kExpLock, sizeof(kExpLock) / sizeof(kExpLock[0]), base, size)) {
        log_fmt(VISE_LOG_ERROR, "[real_names] AOB validation failed: lock prologue mismatch");
        st.hooks_failed = true;
        return false;
    }
    if (!verify_expect(words_of_addr, kExpWordsOf, sizeof(kExpWordsOf) / sizeof(kExpWordsOf[0]), base, size)) {
        log_fmt(VISE_LOG_ERROR, "[real_names] AOB validation failed: words_of prologue mismatch");
        st.hooks_failed = true;
        return false;
    }
    if (!verify_expect(unlock_addr, kExpUnlock, sizeof(kExpUnlock) / sizeof(kExpUnlock[0]), base, size)) {
        log_fmt(VISE_LOG_ERROR, "[real_names] AOB validation failed: unlock prologue mismatch");
        st.hooks_failed = true;
        return false;
    }

    const uintptr_t find_entry_addr = resolve_rel32(words_of_addr, 0x0D, base, size);
    bool find_entry_detoured = false;
    if (!verify_find_entry_target(find_entry_addr, base, size, find_entry_detoured)) {
        if (find_entry_addr != 0 && is_memory_accessible(find_entry_addr, 22, false)) {
            const auto* b = reinterpret_cast<const uint8_t*>(find_entry_addr);
            log_fmt(
                VISE_LOG_ERROR,
                "[real_names] AOB validation failed: find_entry mismatch @ 0x%llX bytes=%02X %02X %02X %02X %02X %02X .. %02X %02X %02X %02X %02X %02X",
                static_cast<unsigned long long>(find_entry_addr),
                b[0], b[1], b[2], b[3], b[4], b[5],
                b[16], b[17], b[18], b[19], b[20], b[21]
            );
        } else {
            log_fmt(VISE_LOG_ERROR, "[real_names] AOB validation failed: find_entry address unreadable");
        }
        st.hooks_failed = true;
        return false;
    }

    const uintptr_t get_words_addr = scan_exec_pattern_unique(base, size, kPatGetWords, sizeof(kPatGetWords) / sizeof(kPatGetWords[0]));
    if (get_words_addr == 0 || !is_memory_accessible(get_words_addr, 33, true)) {
        log_fmt(VISE_LOG_ERROR, "[real_names] AOB scan failed: get_words not found uniquely");
        st.hooks_failed = true;
        return false;
    }

    st.hooks.game_base     = base;
    st.hooks.game_size     = size;
    st.hooks.text_lock     = reinterpret_cast<void*>(text_lock_addr);
    st.hooks.lock_fn       = reinterpret_cast<RageLockFn>(lock_addr);
    st.hooks.unlock_fn     = reinterpret_cast<RageUnlockFn>(unlock_addr);
    st.hooks.find_entry_fn = reinterpret_cast<RageFindEntryFn>(find_entry_addr);
    st.hooks.get_words_fn  = reinterpret_cast<void*>(get_words_addr);
    st.hooks.ready         = true;

    log_fmt(
        VISE_LOG_INFO,
        "[real_names] located GTA VI text table hooks (base=0x%llX size=0x%llX find_entry_detoured=%s)",
        static_cast<unsigned long long>(base),
        static_cast<unsigned long long>(size),
        find_entry_detoured ? "yes" : "no"
    );
    return true;
}

RageTextEntry* find_verified_entry_locked(uint32_t hash) {
    const auto& hk = g_state->hooks;
    if (!hk.ready || hash == 0) {
        return nullptr;
    }
    uint64_t ctx = 0xFFFFFFFF00000000ULL;
    RageTextEntry* e = hk.find_entry_fn(&ctx, hash, 1, 0ULL);
    if (!e || !e->vtable || e->vtable[1] != hk.get_words_fn) {
        return nullptr;
    }
    return e;
}

bool register_and_apply_locked(uint32_t label_hash, std::string_view real_name, LabelKind kind, bool should_apply_now) {
    auto& st = *g_state;
    if (label_hash == 0 || real_name.empty()) {
        return false;
    }
    auto it = st.hash_to_slot.find(label_hash);
    if (it != st.hash_to_slot.end()) {
        OverrideSlot& existing = st.slots[it->second];
        if (should_apply_now && !existing.active) {
            RageTextEntry* e = find_verified_entry_locked(label_hash);
            if (e && e->text) {
                if (e->text != existing.patched_ptr) {
                    existing.orig_ptr = e->text;
                    e->text = existing.patched_ptr;
                }
                existing.active = true;
            }
        }
        return true;
    }

    RageTextEntry* e = find_verified_entry_locked(label_hash);
    if (!e || !e->text || e->text[0] == '\0') {
        return false;
    }

    const std::string patched = build_dual_label(std::string_view(e->text), real_name);
    if (patched.empty()) {
        return false;
    }
    const char* stable_ptr = st.arena.alloc_copy(patched);
    if (!stable_ptr) {
        return false;
    }

    OverrideSlot slot{};
    slot.label_hash  = label_hash;
    slot.kind        = kind;
    slot.orig_ptr    = e->text;
    slot.patched_ptr = stable_ptr;
    slot.active      = false;

    if (should_apply_now) {
        e->text     = stable_ptr;
        slot.active = true;
    }

    const std::size_t idx = st.slots.size();
    st.slots.push_back(slot);
    st.hash_to_slot.emplace(label_hash, idx);
    return true;
}

void run_sync_pass() {
    auto& st = *g_state;
    if (!st.hooks.ready || !st.enabled) {
        return;
    }

    LARGE_INTEGER qpc_freq{};
    LARGE_INTEGER qpc_t0{};
    QueryPerformanceFrequency(&qpc_freq);
    QueryPerformanceCounter(&qpc_t0);

    // Phase A (NO text_lock held): resolve vehicle display hashes via safe u64->u32 native
    for (std::size_t i = 0; i < real_names_data::kVehicleCount; ++i) {
        if (!st.veh_queried[i]) {
            const uint32_t lbl = query_vehicle_display_hash(real_names_data::kVehicles[i].mm3_hash);
            if (lbl != 0) {
                st.veh_label_hashes[i] = lbl;
                st.veh_queried[i]      = true;
            }
        }
    }

    // Phase B (acquire text_lock ONCE, patch all pending labels, immediately unlock)
    std::size_t applied_weapons  = 0;
    std::size_t applied_vehicles = 0;
    std::size_t applied_makes    = 0;

    st.hooks.lock_fn(st.hooks.text_lock);

    for (std::size_t i = 0; i < real_names_data::kWeaponCount; ++i) {
        const auto& w = real_names_data::kWeapons[i];
        if (register_and_apply_locked(w.label_hash, w.real_name, LabelKind::Weapon, true)) {
            ++applied_weapons;
        }
    }

    for (std::size_t i = 0; i < real_names_data::kVehicleCount; ++i) {
        const auto& v = real_names_data::kVehicles[i];
        uint32_t lbl  = st.veh_label_hashes[i];
        if (lbl == 0 && v.joaat_hash != 0) {
            if (find_verified_entry_locked(v.joaat_hash) != nullptr) {
                lbl                    = v.joaat_hash;
                st.veh_label_hashes[i] = lbl;
                st.veh_queried[i]      = true;
            } else if (v.disp_joaat_hash != 0 && find_verified_entry_locked(v.disp_joaat_hash) != nullptr) {
                lbl                    = v.disp_joaat_hash;
                st.veh_label_hashes[i] = lbl;
                st.veh_queried[i]      = true;
            }
        }
        if (lbl == 0) {
            continue;
        }
        if (v.is_secondary && st.hash_to_slot.find(lbl) != st.hash_to_slot.end()) {
            continue;
        }
        if (register_and_apply_locked(lbl, v.real_name, LabelKind::Vehicle, true)) {
            ++applied_vehicles;
        }
    }

    for (std::size_t i = 0; i < real_names_data::kMakeCount; ++i) {
        const auto& m = real_names_data::kMakes[i];
        if (st.hash_to_slot.find(m.joaat_hash) != st.hash_to_slot.end()) {
            const auto& existing = st.slots[st.hash_to_slot[m.joaat_hash]];
            if (existing.kind == LabelKind::Make && existing.active) {
                ++applied_makes;
            }
            continue;
        }
        if (register_and_apply_locked(m.joaat_hash, m.real_name, LabelKind::Make, st.makes_enabled)) {
            if (st.makes_enabled) {
                ++applied_makes;
            }
        }
    }

    st.hooks.unlock_fn(st.hooks.text_lock);

    LARGE_INTEGER qpc_t1{};
    QueryPerformanceCounter(&qpc_t1);
    const double elapsed_ms = (qpc_freq.QuadPart > 0)
        ? (static_cast<double>(qpc_t1.QuadPart - qpc_t0.QuadPart) * 1000.0 / static_cast<double>(qpc_freq.QuadPart))
        : 0.0;

    if (applied_weapons >= kReadyWeaponMin && applied_vehicles >= kReadyVehicleMin) {
        st.text_table_ready = true;
    }

    if (st.text_table_ready && !st.summary_logged) {
        st.summary_logged = true;
        log_fmt(
            VISE_LOG_INFO,
            "[real_names] active (%s): %zu/%zu weapons + %zu/%zu vehicles (+ %zu/%zu makes) = %zu total labels in %.2f ms",
            kEditionTag,
            applied_weapons, real_names_data::kWeaponCount,
            applied_vehicles, real_names_data::kVehicleCount,
            applied_makes, real_names_data::kMakeCount,
            st.slots.size(),
            elapsed_ms
        );
    }

    if (applied_weapons >= real_names_data::kWeaponCount &&
        applied_vehicles + 1 >= real_names_data::kVehicleCount) {
        st.initial_sync_done = true;
    } else if (st.text_table_ready) {
        ++st.post_ready_retries;
        if (st.post_ready_retries >= kMaxPostReadyRetries) {
            st.initial_sync_done = true;
            log_fmt(
                VISE_LOG_INFO,
                "[real_names] settled after %d passes: %zu/%zu weapons + %zu/%zu vehicles (%zu total labels)",
                st.post_ready_retries,
                applied_weapons, real_names_data::kWeaponCount,
                applied_vehicles, real_names_data::kVehicleCount,
                st.slots.size()
            );
        }
    }
}

void run_keepalive_pass() {
    auto& st = *g_state;
    if (!st.hooks.ready || !st.enabled || st.slots.empty()) {
        return;
    }
    st.hooks.lock_fn(st.hooks.text_lock);
    for (auto& slot : st.slots) {
        const bool want_active = st.enabled && (slot.kind != LabelKind::Make || st.makes_enabled);
        if (!want_active) {
            continue;
        }
        RageTextEntry* e = find_verified_entry_locked(slot.label_hash);
        if (!e) {
            continue;
        }
        if (e->text != slot.patched_ptr) {
            if (e->text != nullptr) {
                slot.orig_ptr = e->text;
            }
            e->text     = slot.patched_ptr;
            slot.active = true;
        }
    }
    st.hooks.unlock_fn(st.hooks.text_lock);
}

void set_slots_enabled_locked(bool target_enabled, bool only_makes) {
    auto& st = *g_state;
    for (auto& slot : st.slots) {
        if (only_makes && slot.kind != LabelKind::Make) {
            continue;
        }
        const bool want = target_enabled && (slot.kind != LabelKind::Make || st.makes_enabled);
        RageTextEntry* e = find_verified_entry_locked(slot.label_hash);
        if (!e) {
            slot.active = false;
            continue;
        }
        if (want) {
            if (e->text != slot.patched_ptr) {
                if (e->text != nullptr) {
                    slot.orig_ptr = e->text;
                }
                e->text = slot.patched_ptr;
            }
            slot.active = true;
        } else {
            if (e->text == slot.patched_ptr && slot.orig_ptr != nullptr) {
                e->text = slot.orig_ptr;
            }
            slot.active = false;
        }
    }
}

void apply_toggle_enabled() {
    auto& st = *g_state;
    st.enabled = !st.enabled;
    if (st.hooks.ready && !st.slots.empty()) {
        st.hooks.lock_fn(st.hooks.text_lock);
        set_slots_enabled_locked(st.enabled, false);
        st.hooks.unlock_fn(st.hooks.text_lock);
    }
    if (st.enabled) {
        if (!st.initial_sync_done) {
            run_sync_pass();
        }
        log_fmt(VISE_LOG_INFO, "[real_names] ON (Ctrl+F11) — %zu labels active", st.slots.size());
        show_hint(kHintEnabledOn);
    } else {
        log_fmt(VISE_LOG_INFO, "[real_names] OFF (Ctrl+F11) — original game names restored");
        show_hint(kHintEnabledOff);
    }
}

void apply_toggle_makes() {
    auto& st = *g_state;
    st.makes_enabled = !st.makes_enabled;
    if (st.hooks.ready && st.enabled && !st.slots.empty()) {
        st.hooks.lock_fn(st.hooks.text_lock);
        set_slots_enabled_locked(true, true);
        st.hooks.unlock_fn(st.hooks.text_lock);
    }
    if (st.makes_enabled) {
        log_fmt(VISE_LOG_INFO, "[real_names] manufacturer brand labels ON (Ctrl+Shift+F11)");
        show_hint(kHintMakesOn);
    } else {
        log_fmt(VISE_LOG_INFO, "[real_names] manufacturer brand labels OFF (Ctrl+Shift+F11)");
        show_hint(kHintMakesOff);
    }
}

void poll_hotkeys() {
    auto& st = *g_state;
    const bool f11_down     = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    const bool just_pressed = f11_down && !st.prev_f11_down;
    st.prev_f11_down        = f11_down;
    if (!just_pressed || !is_game_window_foreground()) {
        return;
    }
    const bool ctrl_down  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt_down   = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift_down = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    if (!ctrl_down || alt_down) {
        return;
    }
    if (shift_down) {
        apply_toggle_makes();
    } else {
        apply_toggle_enabled();
    }
}

void on_tick(void* /*user*/, double dt_seconds) {
    if (!g_state || g_state->hooks_failed) {
        return;
    }
    auto& st = *g_state;
    const double safe_dt = (dt_seconds > 0.0 && dt_seconds < 1.0) ? dt_seconds : (1.0 / 30.0);

    if (!st.hooks.ready) {
        st.retry_acc += safe_dt;
        if (st.retry_acc < kInitRetryIntervalS) {
            return;
        }
        st.retry_acc = 0.0;
        if (!probe_text_table_via_native()) {
            return;
        }
        st.game_thread_id = GetCurrentThreadId();
        if (!locate_text_table_hooks()) {
            return;
        }
        run_sync_pass();
        st.keepalive_acc = 0.0;
        return;
    }

    if (GetCurrentThreadId() != st.game_thread_id) {
        return;
    }

    poll_hotkeys();

    if (!st.enabled) {
        return;
    }

    if (!st.initial_sync_done) {
        st.retry_acc += safe_dt;
        if (st.retry_acc >= kInitRetryIntervalS) {
            st.retry_acc = 0.0;
            run_sync_pass();
        }
        return;
    }

    st.keepalive_acc += safe_dt;
    if (st.keepalive_acc >= kKeepAliveIntervalS) {
        st.keepalive_acc = 0.0;
        run_keepalive_pass();
    }
}

} // namespace

// ---------------------------------------------------------------------------
// 9. VISE Native Plugin Exports
// ---------------------------------------------------------------------------
extern "C" __declspec(dllexport)
int32_t vise_plugin_init(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    if (!host || !info) {
        return VISE_ERR_INVALID_ARG;
    }
    if (host->struct_size < 0xF0u || host->abi_major != 1 || host->abi_minor < 7) {
        return VISE_ERR_ABI_MISMATCH;
    }
    if (!host->register_tick) {
        return VISE_ERR_NOT_SUPPORTED;
    }

    static constexpr char kName[]    = "real-names";
    static constexpr char kVersion[] = "2.0.0";
    static constexpr char kAuthor[]  = "Standdy19";

    info->struct_size = sizeof(vise_plugin_info_v1);
    info->abi_major   = 1;
    info->abi_minor   = 7;
    info->name        = { kName, sizeof(kName) - 1 };
    info->version     = { kVersion, sizeof(kVersion) - 1 };
    info->author      = { kAuthor, sizeof(kAuthor) - 1 };

    if (g_state != nullptr) {
        return VISE_OK;
    }

    auto* st = new PluginState();
    st->host = host;
    st->slots.reserve(real_names_data::kWeaponCount + real_names_data::kVehicleCount + real_names_data::kMakeCount + 16);
    st->hash_to_slot.reserve(512);

    uint64_t handle = 0;
    const int32_t reg = host->register_tick(host->ctx, &on_tick, nullptr, &handle);
    if (reg != VISE_OK) {
        delete st;
        return reg;
    }
    st->tick_handle = handle;
    g_state = st;

    log_fmt(
        VISE_LOG_INFO,
        "[real_names] v2.0.0 (%s) by Standdy19 loaded (%zu weapons + %zu vehicles + %zu makes) | Ctrl+F11=toggle, Ctrl+Shift+F11=brands",
        kEditionTag,
        real_names_data::kWeaponCount,
        real_names_data::kVehicleCount,
        real_names_data::kMakeCount
    );
    return VISE_OK;
}

extern "C" __declspec(dllexport)
void vise_plugin_shutdown(const vise_host_api_v1* host) {
    auto* st = g_state;
    if (!st) {
        return;
    }
    const vise_host_api_v1* api = host ? host : st->host;
    if (api && api->struct_size >= 0x28 && api->unregister_tick && st->tick_handle != 0) {
        api->unregister_tick(api->ctx, st->tick_handle);
        st->tick_handle = 0;
    }
    if (st->hooks.ready && !st->slots.empty() && GetCurrentThreadId() == st->game_thread_id) {
        st->hooks.lock_fn(st->hooks.text_lock);
        set_slots_enabled_locked(false, false);
        st->hooks.unlock_fn(st->hooks.text_lock);
    }
    g_state = nullptr;
    delete st;
}
