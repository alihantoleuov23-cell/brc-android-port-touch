#define _GNU_SOURCE
#include "hook_arm64.h"

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define A64_MAX_HOOKS 128
#define A64_PATCH_INSNS 4
#define A64_PATCH_BYTES (A64_PATCH_INSNS * 4)
#define A64_TRAMP_SLOTS 128
#define A64_TRAMP_WORDS 48
#define A64_TRAMP_BYTES (A64_TRAMP_WORDS * 4)

typedef struct {
    void* target;
    void* detour;
    void* tramp;
    char name[64];
} A64HookEntry;

static A64HookEntry g_hooks[A64_MAX_HOOKS];
static int g_hook_count = 0;
#if defined(__aarch64__)
static uint8_t* g_tramp_pool = NULL;
static int g_tramp_used = 0;
#endif
static a64_log_fn g_log_fn = NULL;

void a64_hook_set_logger(a64_log_fn fn) { g_log_fn = fn; }
int a64_hook_count(void) { return g_hook_count; }

static int64_t sign_extend(uint64_t val, int bits) {
    uint64_t sign = 1ULL << (bits - 1);
    val &= (1ULL << bits) - 1ULL;
    return (int64_t)((val ^ sign) - sign);
}

static uint32_t* emit_mov_u64(uint32_t* out, uint32_t rd, uint64_t val) {
    *out++ = 0xD2800000u | (uint32_t)((val & 0xFFFFu) << 5) | (rd & 0x1Fu);
    *out++ = 0xF2A00000u | (uint32_t)(((val >> 16) & 0xFFFFu) << 5) | (rd & 0x1Fu);
    *out++ = 0xF2C00000u | (uint32_t)(((val >> 32) & 0xFFFFu) << 5) | (rd & 0x1Fu);
    *out++ = 0xF2E00000u | (uint32_t)(((val >> 48) & 0xFFFFu) << 5) | (rd & 0x1Fu);
    return out;
}

static uint32_t* emit_abs_br_x17(uint32_t* out, uint64_t target) {
    out = emit_mov_u64(out, 17u, target);
    *out++ = 0xD61F0220u;
    return out;
}

static uint32_t* emit_abs_blr_x17(uint32_t* out, uint64_t target) {
    out = emit_mov_u64(out, 17u, target);
    *out++ = 0xD63F0220u;
    return out;
}

static int in_patched_range(uint64_t target, uint64_t orig_start) {
    return (target >= orig_start && target < orig_start + A64_PATCH_BYTES);
}

static uint32_t* relocate_insn(uint32_t insn, uint64_t pc, uint64_t orig_start, uint32_t* out) {
    if ((insn & 0x9F000000u) == 0x90000000u) {
        uint32_t rd = insn & 0x1Fu;
        if (rd == 16u || rd == 17u) return NULL;
        uint32_t immlo = (insn >> 29) & 0x3u;
        uint32_t immhi = (insn >> 5) & 0x7FFFFu;
        int64_t imm = sign_extend(((uint64_t)immhi << 2) | immlo, 21) * 4096LL;
        return emit_mov_u64(out, rd, (pc & ~0xFFFULL) + (uint64_t)imm);
    }
    if ((insn & 0x9F000000u) == 0x10000000u) {
        uint32_t rd = insn & 0x1Fu;
        if (rd == 16u || rd == 17u) return NULL;
        uint32_t immlo = (insn >> 29) & 0x3u;
        uint32_t immhi = (insn >> 5) & 0x7FFFFu;
        int64_t imm = sign_extend(((uint64_t)immhi << 2) | immlo, 21);
        return emit_mov_u64(out, rd, pc + (uint64_t)imm);
    }
    if ((insn & 0x7C000000u) == 0x14000000u) {
        uint32_t is_bl = (insn >> 31) & 1u;
        int64_t imm = sign_extend(insn & 0x03FFFFFFu, 26) * 4LL;
        uint64_t target = pc + (uint64_t)imm;
        if (in_patched_range(target, orig_start)) return NULL;
        return is_bl ? emit_abs_blr_x17(out, target) : emit_abs_br_x17(out, target);
    }
    if ((insn & 0xFF000010u) == 0x54000000u) {
        uint32_t cond = insn & 0xFu;
        int64_t imm = sign_extend((insn >> 5) & 0x7FFFFu, 19) * 4LL;
        uint64_t target = pc + (uint64_t)imm;
        if (in_patched_range(target, orig_start)) return NULL;
        *out++ = 0x54000000u | (6u << 5) | (cond ^ 1u);
        return emit_abs_br_x17(out, target);
    }
    if ((insn & 0x7E000000u) == 0x34000000u) {
        uint32_t rt = insn & 0x1Fu;
        if (rt == 17u) return NULL;
        int64_t imm = sign_extend((insn >> 5) & 0x7FFFFu, 19) * 4LL;
        uint64_t target = pc + (uint64_t)imm;
        if (in_patched_range(target, orig_start)) return NULL;
        *out++ = ((insn & ~(0x7FFFFu << 5)) ^ (1u << 24)) | (6u << 5);
        return emit_abs_br_x17(out, target);
    }
    if ((insn & 0x7E000000u) == 0x36000000u) {
        uint32_t rt = insn & 0x1Fu;
        if (rt == 17u) return NULL;
        int64_t imm = sign_extend((insn >> 5) & 0x3FFFu, 14) * 4LL;
        uint64_t target = pc + (uint64_t)imm;
        if (in_patched_range(target, orig_start)) return NULL;
        *out++ = ((insn & ~(0x3FFFu << 5)) ^ (1u << 24)) | (6u << 5);
        return emit_abs_br_x17(out, target);
    }
    if ((insn & 0x3B000000u) == 0x18000000u) {
        uint32_t opc = (insn >> 30) & 0x3u;
        uint32_t is_simd = (insn >> 26) & 0x1u;
        uint32_t rt = insn & 0x1Fu;
        int64_t imm = sign_extend((insn >> 5) & 0x7FFFFu, 19) * 4LL;
        uint64_t target = pc + (uint64_t)imm;
        if (!is_simd) {
            if (opc == 3u) { *out++ = 0xD503201Fu; return out; }
            if (rt == 17u) return NULL;
            out = emit_mov_u64(out, 17u, target);
            if (opc == 0u) *out++ = 0xB9400220u | rt;
            else if (opc == 1u) *out++ = 0xF9400220u | rt;
            else *out++ = 0xB9800220u | rt;
            return out;
        } else {
            out = emit_mov_u64(out, 17u, target);
            if (opc == 0u) *out++ = 0xBD400220u | rt;
            else if (opc == 1u) *out++ = 0xFD400220u | rt;
            else if (opc == 2u) *out++ = 0x3DC00220u | rt;
            else return NULL;
            return out;
        }
    }
    *out++ = insn;
    return out;
}

#if defined(__aarch64__)
static int ensure_tramp_pool(void) {
    if (g_tramp_pool) return 0;
    size_t sz = (size_t)A64_TRAMP_SLOTS * (size_t)A64_TRAMP_BYTES;
    long ps = sysconf(_SC_PAGESIZE);
    if (ps <= 0) ps = 4096;
    sz = (sz + (size_t)ps - 1u) & ~((size_t)ps - 1u);
    void* mem = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) return -1;
    g_tramp_pool = (uint8_t*)mem;
    g_tramp_used = 0;
    return 0;
}

static int protect_range(void* addr, size_t len, int prot) {
    long ps = sysconf(_SC_PAGESIZE);
    if (ps <= 0) ps = 4096;
    uintptr_t start = (uintptr_t)addr & ~((uintptr_t)ps - 1u);
    uintptr_t end = ((uintptr_t)addr + len + (uintptr_t)ps - 1u) & ~((uintptr_t)ps - 1u);
    return mprotect((void*)start, end - start, prot);
}
#endif

int a64_hook_function(void* target, void* detour, void** orig_out, const char* name) {
    const char* nm = name ? name : "unnamed";
    if (!target || !detour || !orig_out) return -1;
    uintptr_t taddr = (uintptr_t)target;
    if (taddr < 0x10000u || (taddr & 3u) != 0u) {
        if (g_log_fn) g_log_fn("CB_HOOK", "FAIL %s bad addr=%p", nm, target);
        return -2;
    }
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].target == target) { *orig_out = g_hooks[i].tramp; return 1; }
    }
    if (g_hook_count >= A64_MAX_HOOKS) {
        if (g_log_fn) g_log_fn("CB_HOOK", "FAIL %s pool full", nm);
        return -3;
    }
#if !defined(__aarch64__)
    (void)relocate_insn;
    if (g_log_fn) g_log_fn("CB_HOOK", "SKIP %s (non-arm64 build)", nm);
    return -99;
#else
    if (g_tramp_used >= A64_TRAMP_SLOTS) {
        if (g_log_fn) g_log_fn("CB_HOOK", "FAIL %s tramp pool full", nm);
        return -3;
    }
    if (ensure_tramp_pool() != 0) {
        if (g_log_fn) g_log_fn("CB_HOOK", "FAIL %s mmap pool failed", nm);
        return -4;
    }
    uint32_t* tramp = (uint32_t*)(g_tramp_pool + (size_t)g_tramp_used * A64_TRAMP_BYTES);
    uint32_t orig_insns[A64_PATCH_INSNS];
    memcpy(orig_insns, target, A64_PATCH_BYTES);
    for (int i = 0; i < A64_PATCH_INSNS - 1; i++) {
        if (orig_insns[i] == 0xD65F03C0u) {
            if (g_log_fn) g_log_fn("CB_HOOK", "SKIP %s too short (RET at insn[%d])", nm, i);
            return -6;
        }
    }
    if (protect_range(tramp, A64_TRAMP_BYTES, PROT_READ | PROT_WRITE) != 0) return -5;
    uint32_t* cur = tramp;
    for (int i = 0; i < A64_PATCH_INSNS; i++) {
        uint32_t* next = relocate_insn(orig_insns[i], (uint64_t)taddr + (uint64_t)i * 4u, (uint64_t)taddr, cur);
        if (!next || (size_t)(next - tramp) > (A64_TRAMP_WORDS - 6)) {
            if (g_log_fn) g_log_fn("CB_HOOK", "SKIP %s unsupported prologue insn[%d]=0x%08x", nm, i, orig_insns[i]);
            return -6;
        }
        cur = next;
    }
    cur = emit_abs_br_x17(cur, (uint64_t)taddr + A64_PATCH_BYTES);
    size_t tramp_bytes = (size_t)(cur - tramp) * 4u;
    __builtin___clear_cache((char*)tramp, (char*)tramp + tramp_bytes);
    if (protect_range(tramp, A64_TRAMP_BYTES, PROT_READ | PROT_EXEC) != 0) return -7;
    if (protect_range(target, A64_PATCH_BYTES, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return -8;
    uint32_t patch[A64_PATCH_INSNS];
    uint64_t daddr = (uint64_t)(uintptr_t)detour;
    patch[0] = 0x58000050u;
    patch[1] = 0xD61F0200u;
    patch[2] = (uint32_t)(daddr & 0xFFFFFFFFu);
    patch[3] = (uint32_t)((daddr >> 32) & 0xFFFFFFFFu);
    memcpy(target, patch, A64_PATCH_BYTES);
    __builtin___clear_cache((char*)target, (char*)target + A64_PATCH_BYTES);
    (void)protect_range(target, A64_PATCH_BYTES, PROT_READ | PROT_EXEC);
    A64HookEntry* e = &g_hooks[g_hook_count++];
    e->target = target; e->detour = detour; e->tramp = tramp;
    snprintf(e->name, sizeof(e->name), "%s", nm);
    g_tramp_used++;
    *orig_out = tramp;
    if (g_log_fn) g_log_fn("CB_HOOK", "OK %s mp=%p detour=%p tramp=%p (%zuB) p0=%08x p1=%08x", nm, target, detour, (void*)tramp, tramp_bytes, orig_insns[0], orig_insns[1]);
    return 0;
#endif
}

int a64_hook_il2cpp_method(void* method_info, void* detour, void** orig_out, const char* name) {
    const char* nm = name ? name : "unnamed";
    if (!method_info || (uintptr_t)method_info < 0x10000u) return -1;
    void* mp = *(void* const*)((const uint8_t*)method_info + 0x00);
    if (!mp || (uintptr_t)mp < 0x10000u) return -1;
    Dl_info di;
    if (!dladdr(mp, &di) || !di.dli_fbase) {
        if (g_log_fn) g_log_fn("CB_HOOK", "SKIP %s (dladdr failed mp=%p)", nm, mp);
        return -1;
    }
    return a64_hook_function(mp, detour, orig_out, nm);
}
