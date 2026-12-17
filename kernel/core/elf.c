// kernel/elf.c
#include "elf.h"
#include "sched.h"
#include "memory.h"
#include "../arch/x86_64/paging.h"
#include "../../include/string.h"
#include "../drivers/gpu/drm.h"

#define USER_LOW_LIMIT 0x40000000

#define PF_X        (1 << 0)
#define PF_W        (1 << 1)
#define PF_R        (1 << 2)

static int elf_check_header(elf64_hdr_t *hdr) {
    if (*(u32*)hdr->ident != ELF_MAGIC) return -1;
    if (hdr->ident[4] != 2) return -1;
    if (hdr->ident[5] != 1) return -1;
    if (hdr->type != ET_EXEC && hdr->type != ET_DYN) return -1;
    if (hdr->machine != 0x3E) return -1;
    return 0;
}

static u64 push_to_user_stack(u64* pml4, u64 rsp, const void* data, u64 size) {
    rsp -= size;
    rsp &= ~0xF;

    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    __asm__ volatile("mov %0, %%cr3" : : "r"(pml4) : "memory");

    memcpy((void*)rsp, data, size);

    __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
    return rsp;
}

static u64 push_string_to_user_stack(u64* pml4, u64 rsp, const char* str) {
    u64 len = strlen(str) + 1;
    return push_to_user_stack(pml4, rsp, str, len);
}

int elf_get_interp(u8 *data, u32 size, char *out, u32 outsz) {
    if (!data || !out || outsz == 0) return -1;
    out[0] = 0;
    elf64_hdr_t *hdr = (elf64_hdr_t*)data;
    if (elf_check_header(hdr) != 0) return -1;
    for (int i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(data + hdr->phoff + i * hdr->phentsize);
        if (ph->type != PT_INTERP) continue;
        u64 n = ph->filesz;
        if (n >= outsz) n = outsz - 1;
        if (ph->offset + n > size) return -1;
        memcpy(out, data + ph->offset, n);
        out[n] = 0;
        return 0;
    }
    return -1;
}

static u64 elf_load_at_locked(u8 *data, u32 size, u64* pml4, u64* out_max_vaddr, u64 load_bias, void* out_tls_ptr);
u64 elf_load_at(u8 *data, u32 size, u64* pml4, u64* out_max_vaddr, u64 load_bias, void* out_tls_ptr) {
    extern u64 kcr3_enter(void); extern void kcr3_exit(u64 old_cr3);
    u64 old = kcr3_enter();
    u64 r = elf_load_at_locked(data, size, pml4, out_max_vaddr, load_bias, out_tls_ptr);
    kcr3_exit(old);
    return r;
}
static u64 elf_load_at_locked(u8 *data, u32 size, u64* pml4, u64* out_max_vaddr, u64 load_bias, void* out_tls_ptr) {
    elf_tls_info_t* out_tls = (elf_tls_info_t*)out_tls_ptr;
    if (out_tls) { out_tls->present = 0; out_tls->vaddr = 0; out_tls->filesz = 0; out_tls->memsz = 0; out_tls->align = 1; }
    elf64_hdr_t *hdr = (elf64_hdr_t*)data;
    if (elf_check_header(hdr) != 0) {
        print("[elf] bad header magic="); printhex(*(u32*)hdr->ident);
        print(" class="); printhex(hdr->ident[4]);
        print(" data="); printhex(hdr->ident[5]);
        print(" type="); printhex(hdr->type);
        print(" machine="); printhex(hdr->machine);
        print(" size="); printhex(size);
        print("\n");
        return 0;
    }
    u64 min_vaddr = 0xFFFFFFFFFFFFFFFFULL;
    for (int i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(data + hdr->phoff + i * hdr->phentsize);
        if (ph->type == PT_LOAD && ph->vaddr < min_vaddr) min_vaddr = ph->vaddr;
    }
    if (min_vaddr == 0xFFFFFFFFFFFFFFFFULL) min_vaddr = 0;
    u64 base = (hdr->type == ET_EXEC) ? 0 : (load_bias - (min_vaddr & ~0xFFFULL));
    u64 max_vaddr = 0;
    u64 span_lo = 0xFFFFFFFFFFFFFFFFULL;
    u64 span_hi = 0;

    for (int i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(data + hdr->phoff + i * hdr->phentsize);
        if (ph->type == PT_INTERP) {
            char interp[256];
            u64 n = ph->filesz;
            if (n >= sizeof(interp)) n = sizeof(interp) - 1;
            if (ph->offset + n <= size) {
                memcpy(interp, data + ph->offset, n);
                interp[n] = 0;
            }
            continue;
        }
        if (ph->type == PT_TLS && out_tls) {
            out_tls->present = 1;
            out_tls->vaddr = ph->vaddr + base;
            out_tls->filesz = ph->filesz;
            out_tls->memsz = ph->memsz;
            out_tls->align = ph->align ? ph->align : 1;
            continue;
        }
        if (ph->type != PT_LOAD || !ph->memsz) continue;
        u64 vaddr = ph->vaddr + base;
        if (vaddr < 0x10000) {
            print("[elf] vaddr too low\n");
            return 0;
        }
        u64 lo = vaddr & ~0xFFFULL;
        u64 hi = (vaddr + ph->memsz + 4095) & ~0xFFFULL;
        if (lo < span_lo) span_lo = lo;
        if (hi > span_hi) span_hi = hi;
        if (vaddr + ph->memsz > max_vaddr) max_vaddr = vaddr + ph->memsz;
    }
    if (span_hi <= span_lo) return hdr->entry + base;
    u64 span_pages = (span_hi - span_lo) / 4096;
    if (!span_pages || span_pages > (64ULL << 20)) { print("[elf] segment span invalid\n"); return 0; }
    u64* seg_frames = kmalloc(span_pages * sizeof(u64));
    if (!seg_frames) { print("[elf] frame table alloc fail\n"); return 0; }
    for (u64 i = 0; i < span_pages; i++) seg_frames[i] = 0;

    /* Map the UNION of all PT_LOAD pages exactly once.  Do not probe the
     * destination address space for "existing" pages: a fresh AS inherits
     * deep-copied kernel identity entries, so low/high VAs can resolve to
     * kernel frames before this loader has installed anything.  Straddle
     * pages shared by two segments get one private frame, merged flags
     * (writable if any covering segment is PF_W; executable if any is
     * PF_X), and are zeroed once before any segment bytes are copied. */
    for (int i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(data + hdr->phoff + i * hdr->phentsize);
        if (ph->type != PT_LOAD || !ph->memsz) continue;
        u64 vaddr = ph->vaddr + base;
        u64 start_page = vaddr & ~0xFFFULL;
        u64 end_page = (vaddr + ph->memsz + 4095) & ~0xFFFULL;
        for (u64 virt = start_page; virt < end_page; virt += 4096) {
            u64 idx = (virt - span_lo) / 4096;
            u64 phys = seg_frames[idx];
            int fresh = 0;
            if (!phys) {
                phys = (u64)pmm_alloc_page();
                if (!phys) { print("[elf] pmm alloc fail\n"); kfree(seg_frames); return 0; }
                fresh = 1;
                paging_map(phys, phys, PAGE_PRESENT | PAGE_WRITABLE);
                memset((void*)phys, 0, 4096);
                seg_frames[idx] = phys;
            }
            u64 want_w = (ph->flags & PF_W) ? 1 : 0;
            u64 want_x = (ph->flags & PF_X) ? 1 : 0;
            for (int k = 0; k < hdr->phnum; k++) {
                elf64_phdr_t* q = (elf64_phdr_t*)(data + hdr->phoff + k * hdr->phentsize);
                if (q->type != PT_LOAD || !q->memsz) continue;
                u64 qs = q->vaddr + base;
                u64 qe = qs + q->memsz;
                if (virt < qe && virt + 4096 > qs) {
                    if (q->flags & PF_W) want_w = 1;
                    if (q->flags & PF_X) want_x = 1;
                }
            }
            u64 flags = PAGE_PRESENT | PAGE_USER;
            if (want_w) flags |= PAGE_WRITABLE;
            if (!want_x) flags |= PAGE_NX;
            if (paging_map_for_process(pml4, phys, virt, flags) != 0) {
                if (fresh) pmm_free_page((void*)phys);
                print("[elf] map fail\n");
                kfree(seg_frames);
                return 0;
            }
        }
    }

    /* Copy each segment's file bytes into the already-mapped private
     * frames.  Bytes outside every segment's filesz (including BSS and
     * tails of straddle pages) remain zero from the single memset. */
    for (int i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(data + hdr->phoff + i * hdr->phentsize);
        if (ph->type != PT_LOAD || !ph->filesz) continue;
        u64 vaddr = ph->vaddr + base;
        u64 file_lo = vaddr;
        u64 file_hi = vaddr + ph->filesz;
        u64 start_page = vaddr & ~0xFFFULL;
        u64 end_page = (file_hi + 4095) & ~0xFFFULL;
        for (u64 virt = start_page; virt < end_page; virt += 4096) {
            u64 idx = (virt - span_lo) / 4096;
            u64 phys = seg_frames[idx];
            if (!phys) continue;
            u64 c_lo = virt > file_lo ? virt : file_lo;
            u64 c_hi = virt + 4096 < file_hi ? virt + 4096 : file_hi;
            if (c_lo >= c_hi) continue;
            u64 file_off = ph->offset + (c_lo - vaddr);
            u64 copy_size = c_hi - c_lo;
            if (file_off + copy_size <= size) memcpy((void*)(phys + (c_lo - virt)), data + file_off, copy_size);
        }
    }
    kfree(seg_frames);

    if (out_max_vaddr) *out_max_vaddr = (max_vaddr + 4095) & ~4095ULL;
    return hdr->entry + base;
}

u64 elf_load(u8 *data, u32 size, u64* pml4, u64* out_max_vaddr, void* out_tls_ptr) {
    elf_tls_info_t* out_tls = (elf_tls_info_t*)out_tls_ptr;
    elf64_hdr_t *hdr = (elf64_hdr_t*)data;
    if (elf_check_header(hdr) != 0) {
        print("[elf] bad header magic="); printhex(*(u32*)hdr->ident);
        print(" class="); printhex(hdr->ident[4]);
        print(" data="); printhex(hdr->ident[5]);
        print(" type="); printhex(hdr->type);
        print(" machine="); printhex(hdr->machine);
        print(" size="); printhex(size);
        print("\n");
        return 0;
    }
    u64 min_vaddr = 0xFFFFFFFFFFFFFFFFULL;
    for (int i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(data + hdr->phoff + i * hdr->phentsize);
        if (ph->type == PT_LOAD && ph->vaddr < min_vaddr) min_vaddr = ph->vaddr;
    }
    if (min_vaddr == 0xFFFFFFFFFFFFFFFFULL) min_vaddr = 0;
    u64 bias = (hdr->type == ET_EXEC) ? 0 : (0x40000000ULL - min_vaddr);
    return elf_load_at(data, size, pml4, out_max_vaddr, bias ? 0x40000000ULL : 0, out_tls_ptr);
}

int elf_load_current(u8 *data, u32 size, process_t *p) {
    char interp[256];
    if (elf_get_interp(data, size, interp, sizeof(interp)) == 0) {
        print("[elf] dynamic ELF requires interpreter: ");
        print(interp);
        print("\n");
        print("[elf] dynamic loader not yet implemented\n");
        return -1;
    }

    u64* pml4 = create_address_space();
    if (!pml4) return -1;

    u64 max_vaddr = 0;
    u64 entry = elf_load(data, size, pml4, &max_vaddr, NULL);
    if (entry == 0) {
        free_address_space(pml4);
        return -1;
    }

    u64 user_stack_top = 0x0000004000000000;
    u64 stack_pages = 64;

    for (u64 i = 0; i < stack_pages; i++) {
        u64 phys = (u64)pmm_alloc_page();
        if (!phys) {
            free_address_space(pml4);
            return -1;
        }
        u64 virt = user_stack_top - (stack_pages - i) * 4096;
        if (paging_map_for_process(pml4, phys, virt, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_NX | PAGE_ZRAMABLE) != 0) {
            pmm_free_page((void*)phys);
            free_address_space(pml4);
            return -1;
        }
    }

    u64 old_as = p->cr3;
    p->cr3 = (u64)pml4;
    p->user_rip = entry;
    p->heap_start = max_vaddr;
    p->heap_end = p->heap_start;
    p->mmap_end = MMAP_BASE;
    p->user_rsp = user_stack_top;

    if (old_as && old_as != 0x1000) {
        free_address_space((u64*)old_as);
    }

    return 0;
}
