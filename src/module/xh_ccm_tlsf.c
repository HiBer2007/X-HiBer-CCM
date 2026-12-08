/**
 * @file    xh_ccm_tlsf.c
 * @brief   TLSF（Two-Level Segregated Fit）分配器实现。
 *
 * 特性：
 *   - 分配与释放均为 O(1)（位图找块 + 双向链表摘除）；
 *   - 8 字节粒度，16 字节最小块（8 字节头 + 8 字节最小载荷）；
 *   - 释放时与物理相邻空闲块合并，抑制碎片；
 *   - 纯 C、无外部依赖，可在主机上单元测试。
 *
 * 块布局：
 *   [ size|flags (4B) ][ prev_phys (4B) ][ payload ... ]
 *   flags 低 2 位：bit0 = 本块已用，bit1 = 物理前驱已用。
 *   空闲块的 payload 前 8 字节被复用为 free list 的前驱/后继指针。
 */
#include "xh_ccm_tlsf.h"

#include <string.h>

/* ------------------------------------------------------------------------- */
/* 配置                                                                      */
/* ------------------------------------------------------------------------- */
#define XH_TLSF_ALIGN_SIZE 8u
#define XH_TLSF_SMALL_BLOCK 64u
#define XH_TLSF_SL_LOG2 3u
#define XH_TLSF_SL_COUNT (1u << XH_TLSF_SL_LOG2)
#define XH_TLSF_FL_COUNT 28u
#define XH_TLSF_BLOCK_USED 0x1u
#define XH_TLSF_BLOCK_PREV_USED 0x2u
#define XH_TLSF_SIZE_MASK (~0x3u)

typedef struct XH_CCM_Block {
  uint32_t size;             /**< 含头部大小，低 2 位为标志 */
  struct XH_CCM_Block *prev; /**< 物理前驱 */
} XH_CCM_Block;

/** 空闲块在 payload 起始处叠加的链表指针。 */
typedef struct XH_CCM_v1_FreeLinks {
  struct XH_CCM_Block *next;
  struct XH_CCM_Block *prev;
} XH_CCM_v1_FreeLinks;

/* 头大小与最小载荷都不能硬编码：64 位主机上指针 8 字节，结构体头会因对齐变成 16 字节 */
#define XH_TLSF_HEADER_SIZE ((uint32_t)sizeof(XH_CCM_Block))
#define XH_TLSF_MIN_PAYLOAD ((uint32_t)sizeof(XH_CCM_v1_FreeLinks))
#define XH_TLSF_MIN_BLOCK (XH_TLSF_HEADER_SIZE + XH_TLSF_MIN_PAYLOAD)

static_assert((XH_TLSF_HEADER_SIZE % XH_TLSF_ALIGN_SIZE) == 0u,
              "block header must be a multiple of the alignment");

struct XH_CCM_Tlsf {
  XH_CCM_Block *blocks;  /**< 池起始（prologue） */
  uint32_t fl_bitmap;
  uint32_t sl_bitmap[XH_TLSF_FL_COUNT];
  XH_CCM_Block *free_lists[XH_TLSF_FL_COUNT][XH_TLSF_SL_COUNT];
  uint32_t capacity;   /**< 池总字节数（含头部与双哨兵） */
  uint32_t used;       /**< 当前已分配字节数（含块头） */
  uint32_t peak;       /**< 历史峰值 */
  uint32_t alloc_count;
  uint32_t free_count;
  uint32_t fail_count;
};

/* 存储容量必须在编译期够用 */
static_assert(sizeof(struct XH_CCM_Tlsf) <= XH_CCM_TLSF_INSTANCE_BYTES,
              "XH_CCM_TlsfStorage is too small for XH_CCM_Tlsf");

/* ------------------------------------------------------------------------- */
/* 位运算与块头访问                                                          */
/* ------------------------------------------------------------------------- */
static inline int xh_fls_u32(uint32_t value)
{
  return (value == 0u) ? -1 : (31 - __builtin_clz(value));
}

static inline uint32_t xh_align_up(uint32_t value, uint32_t align)
{
  return (value + (align - 1u)) & ~(align - 1u);
}

static inline uint32_t xh_block_size(const XH_CCM_Block *block)
{
  return block->size & XH_TLSF_SIZE_MASK;
}

static inline bool xh_block_is_used(const XH_CCM_Block *block)
{
  return (block->size & XH_TLSF_BLOCK_USED) != 0u;
}

static inline bool xh_block_is_prev_used(const XH_CCM_Block *block)
{
  return (block->size & XH_TLSF_BLOCK_PREV_USED) != 0u;
}

static inline void xh_block_set_flags(XH_CCM_Block *block, uint32_t size, bool used, bool prev_used)
{
  block->size = (size & XH_TLSF_SIZE_MASK) |
                (used ? XH_TLSF_BLOCK_USED : 0u) |
                (prev_used ? XH_TLSF_BLOCK_PREV_USED : 0u);
}

static inline void xh_block_set_prev_used(XH_CCM_Block *block, bool used)
{
  if (used) {
    block->size |= XH_TLSF_BLOCK_PREV_USED;
  } else {
    block->size &= ~XH_TLSF_BLOCK_PREV_USED;
  }
}

static inline XH_CCM_Block *xh_block_next(const XH_CCM_Block *block)
{
  return (XH_CCM_Block *)((uint8_t *)block + xh_block_size(block));
}

static inline void *xh_block_payload(XH_CCM_Block *block)
{
  return (void *)((uint8_t *)block + XH_TLSF_HEADER_SIZE);
}

static inline XH_CCM_Block *xh_block_from_payload(void *ptr)
{
  return (XH_CCM_Block *)((uint8_t *)ptr - XH_TLSF_HEADER_SIZE);
}

static inline XH_CCM_v1_FreeLinks *xh_block_links(XH_CCM_Block *block)
{
  return (XH_CCM_v1_FreeLinks *)xh_block_payload(block);
}

/* ------------------------------------------------------------------------- */
/* 二级索引映射                                                              */
/* ------------------------------------------------------------------------- */
static inline void xh_mapping_insert(uint32_t size, uint32_t *fl, uint32_t *sl)
{
  if (size < XH_TLSF_SMALL_BLOCK) {
    *fl = 0u;
    *sl = size / (XH_TLSF_SMALL_BLOCK / XH_TLSF_SL_COUNT);
  } else {
    const uint32_t i = (uint32_t)xh_fls_u32(size);
    *fl = i - 5u; /* fls(64) = 6 → fl = 1 */
    *sl = (size >> (i - XH_TLSF_SL_LOG2)) & (XH_TLSF_SL_COUNT - 1u);
  }
}

static inline void xh_mapping_search(uint32_t size, uint32_t *fl, uint32_t *sl)
{
  if (size >= XH_TLSF_SMALL_BLOCK) {
    const uint32_t i = (uint32_t)xh_fls_u32(size);
    size += (1u << (i - XH_TLSF_SL_LOG2)) - 1u;
  }
  xh_mapping_insert(size, fl, sl);
}

/* ------------------------------------------------------------------------- */
/* 空闲链表                                                                  */
/* ------------------------------------------------------------------------- */
static void xh_insert_free_block(XH_CCM_Tlsf *t, XH_CCM_Block *block)
{
  uint32_t fl = 0u;
  uint32_t sl = 0u;
  xh_mapping_insert(xh_block_size(block), &fl, &sl);
  XH_CCM_v1_FreeLinks *links = xh_block_links(block);
  links->prev = NULL;
  links->next = t->free_lists[fl][sl];
  if (links->next != NULL) {
    xh_block_links(links->next)->prev = block;
  }
  t->free_lists[fl][sl] = block;
  t->fl_bitmap |= (1u << fl);
  t->sl_bitmap[fl] |= (1u << sl);
}

static void xh_remove_free_block(XH_CCM_Tlsf *t, XH_CCM_Block *block)
{
  uint32_t fl = 0u;
  uint32_t sl = 0u;
  xh_mapping_insert(xh_block_size(block), &fl, &sl);
  XH_CCM_v1_FreeLinks *links = xh_block_links(block);
  if (links->prev != NULL) {
    xh_block_links(links->prev)->next = links->next;
  } else {
    t->free_lists[fl][sl] = links->next;
  }
  if (links->next != NULL) {
    xh_block_links(links->next)->prev = links->prev;
  }
  if (t->free_lists[fl][sl] == NULL) {
    t->sl_bitmap[fl] &= ~(1u << sl);
    if (t->sl_bitmap[fl] == 0u) {
      t->fl_bitmap &= ~(1u << fl);
    }
  }
  links->next = NULL;
  links->prev = NULL;
}

static XH_CCM_Block *xh_find_suitable(XH_CCM_Tlsf *t, uint32_t size)
{
  uint32_t fl = 0u;
  uint32_t sl = 0u;
  xh_mapping_search(size, &fl, &sl);

  if (fl >= XH_TLSF_FL_COUNT) {
    return NULL;
  }

  uint32_t sl_map = t->sl_bitmap[fl] & (~0u << sl);
  if (sl_map == 0u) {
    const uint32_t fl_map = t->fl_bitmap & (~0u << (fl + 1u));
    if (fl_map == 0u) {
      return NULL;
    }
    fl = (uint32_t)__builtin_ctz(fl_map);
    sl_map = t->sl_bitmap[fl];
    if (sl_map == 0u) {
      return NULL;
    }
  }
  sl = (uint32_t)__builtin_ctz(sl_map);
  XH_CCM_Block *block = t->free_lists[fl][sl];
  if ((block == NULL) || (xh_block_size(block) < size)) {
    return NULL;
  }
  return block;
}

/* ------------------------------------------------------------------------- */
/* 初始化                                                                    */
/* ------------------------------------------------------------------------- */
XH_Status XH_CCM_TlsfInit(XH_CCM_Tlsf *t, void *pool, uint32_t size)
{
  if ((t == NULL) || (pool == NULL)) {
    return XH_STATUS_PTR_NULL;
  }
  memset(t, 0, sizeof(*t));

  const uintptr_t start = (uintptr_t)pool;
  const uintptr_t aligned =
      (start + (XH_TLSF_ALIGN_SIZE - 1u)) & ~(uintptr_t)(XH_TLSF_ALIGN_SIZE - 1u);
  const uint32_t skipped = (uint32_t)(aligned - start);
  if (size < (skipped + (3u * XH_TLSF_MIN_BLOCK))) {
    return XH_STATUS_SIZE_ERR;
  }
  const uint32_t usable = (size - skipped) & ~(XH_TLSF_ALIGN_SIZE - 1u);

  XH_CCM_Block *prologue = (XH_CCM_Block *)aligned;
  XH_CCM_Block *epilogue = (XH_CCM_Block *)((uint8_t *)prologue + usable - XH_TLSF_MIN_BLOCK);

  /* prologue：已用，阻止空闲块向前合并 */
  xh_block_set_flags(prologue, XH_TLSF_MIN_BLOCK, true, true);
  prologue->prev = NULL;

  /* 首个空闲块 */
  XH_CCM_Block *first = (XH_CCM_Block *)((uint8_t *)prologue + XH_TLSF_MIN_BLOCK);
  const uint32_t first_size = (uint32_t)((uint8_t *)epilogue - (uint8_t *)first);
  xh_block_set_flags(first, first_size, false, true);
  first->prev = prologue;

  /* epilogue：已用、大小为 0，作为终止哨兵 */
  xh_block_set_flags(epilogue, 0u, true, false);
  epilogue->prev = first;

  t->blocks = prologue;
  t->capacity = usable;
  xh_insert_free_block(t, first);
  return XH_STATUS_OK;
}

/* ------------------------------------------------------------------------- */
/* 分配与释放                                                                */
/* ------------------------------------------------------------------------- */
void *XH_CCM_TlsfAlloc(XH_CCM_Tlsf *t, uint32_t size)
{
  if ((t == NULL) || (t->blocks == NULL)) {
    return NULL;
  }
  if (size < XH_TLSF_MIN_PAYLOAD) {
    size = XH_TLSF_MIN_PAYLOAD;
  }
  uint32_t need = xh_align_up(size, XH_TLSF_ALIGN_SIZE) + XH_TLSF_HEADER_SIZE;

  XH_CCM_Block *block = xh_find_suitable(t, need);
  if (block == NULL) {
    ++t->fail_count;
    return NULL;
  }

  const uint32_t block_size = xh_block_size(block);
  const bool prev_used = xh_block_is_prev_used(block);
  xh_remove_free_block(t, block);

  if ((block_size - need) >= XH_TLSF_MIN_BLOCK) {
    /* 尾部切出一个新的空闲块 */
    XH_CCM_Block *rest = (XH_CCM_Block *)((uint8_t *)block + need);
    const uint32_t rest_size = block_size - need;
    xh_block_set_flags(rest, rest_size, false, true); /* 前驱（本块）即将标记为已用 */
    rest->prev = block;
    xh_block_next(rest)->prev = rest;
    xh_insert_free_block(t, rest);
    xh_block_set_flags(block, need, true, prev_used);
  } else {
    xh_block_set_flags(block, block_size, true, prev_used);
  }

  xh_block_set_prev_used(xh_block_next(block), true);

  t->used += xh_block_size(block);
  if (t->used > t->peak) {
    t->peak = t->used;
  }
  ++t->alloc_count;
  return xh_block_payload(block);
}

void XH_CCM_TlsfFree(XH_CCM_Tlsf *t, void *ptr)
{
  if ((t == NULL) || (ptr == NULL)) {
    return;
  }
  XH_CCM_Block *block = xh_block_from_payload(ptr);
  if (!xh_block_is_used(block)) {
    ++t->fail_count;
    return; /* 双重释放或非法指针 */
  }

  t->used -= xh_block_size(block);
  ++t->free_count;

  /* 与物理后继合并 */
  XH_CCM_Block *next = xh_block_next(block);
  if ((xh_block_size(next) != 0u) && !xh_block_is_used(next)) {
    const bool self_prev_used = xh_block_is_prev_used(block);
    xh_remove_free_block(t, next);
    xh_block_set_flags(block, xh_block_size(block) + xh_block_size(next), false, self_prev_used);
    xh_block_next(block)->prev = block;
  } else {
    block->size &= ~XH_TLSF_BLOCK_USED;
  }

  /* 与物理前驱合并 */
  if (!xh_block_is_prev_used(block)) {
    XH_CCM_Block *prev = block->prev;
    const bool prev_prev_used = xh_block_is_prev_used(prev);
    xh_remove_free_block(t, prev);
    xh_block_set_flags(prev, xh_block_size(prev) + xh_block_size(block), false, prev_prev_used);
    xh_block_next(prev)->prev = prev;
    block = prev;
  }

  xh_insert_free_block(t, block);
  xh_block_set_prev_used(xh_block_next(block), false);
}

uint32_t XH_CCM_TlsfPayloadSize(XH_CCM_Tlsf *t, void *ptr)
{
  if ((t == NULL) || (ptr == NULL)) {
    return 0u;
  }
  XH_CCM_Block *block = xh_block_from_payload(ptr);
  if (!xh_block_is_used(block)) {
    return 0u;
  }
  const uint32_t size = xh_block_size(block);
  return (size > XH_TLSF_HEADER_SIZE) ? (size - XH_TLSF_HEADER_SIZE) : 0u;
}

/* ------------------------------------------------------------------------- */
/* 统计与自检                                                                */
/* ------------------------------------------------------------------------- */
XH_Status XH_CCM_TlsfGetStats(XH_CCM_Tlsf *t, XH_CCM_TlsfStats *out)
{
  if ((t == NULL) || (out == NULL)) {
    return XH_STATUS_PTR_NULL;
  }
  out->capacity = t->capacity;
  out->used = t->used;
  out->peak = t->peak;
  out->free_bytes = (t->capacity > t->used) ? (t->capacity - t->used) : 0u;
  out->alloc_count = t->alloc_count;
  out->free_count = t->free_count;
  out->fail_count = t->fail_count;
  return XH_STATUS_OK;
}

bool XH_CCM_TlsfCheck(XH_CCM_Tlsf *t)
{
  if ((t == NULL) || (t->blocks == NULL)) {
    return false;
  }
  uint32_t total = 0u;
  XH_CCM_Block *block = t->blocks;
  XH_CCM_Block *prev = NULL;
  while (block != NULL) {
    const uint32_t size = xh_block_size(block);
    if (size == 0u) {
      break;
    }
    if (prev != NULL) {
      if (block->prev != prev) {
        return false;
      }
      /* 前驱空闲则本块的 PREV_USED 必须为 0，反之必须是 1 */
      const bool should_be_prev_used = xh_block_is_used(prev);
      if (xh_block_is_prev_used(block) != should_be_prev_used) {
        return false;
      }
    }
    total += size;
    prev = block;
    block = xh_block_next(block);
  }
  /* 链尾是大小为 0 的 epilogue 哨兵，但它实际占用一个最小块的空间 */
  return (total + XH_TLSF_MIN_BLOCK) == t->capacity;
}

void XH_CCM_TlsfWalk(const XH_CCM_Tlsf *t, XH_CCM_TlsfWalkFn fn, void *ctx)
{
  if ((t == NULL) || (t->blocks == NULL) || (fn == NULL)) {
    return;
  }
  /* 跳过 prologue（首块，恒为已用哨兵），沿物理链走到 size==0 的 epilogue */
  XH_CCM_Block *block = xh_block_next(t->blocks);
  while (block != NULL) {
    const uint32_t size = xh_block_size(block);
    if (size == 0u) {
      break;
    }
    if (xh_block_is_used(block)) {
      const uint32_t bytes = (size > XH_TLSF_HEADER_SIZE) ? (size - XH_TLSF_HEADER_SIZE) : 0u;
      fn(ctx, xh_block_payload(block), bytes);
    }
    block = xh_block_next(block);
  }
}
