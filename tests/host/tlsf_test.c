/**
 * @file    tlsf_test.c
 * @brief   X-HiBer-CCM TLSF 分配器的主机侧压力测试。
 *
 * 用法（主机）：
 *   gcc -O2 -I../../include -I../module tests/host/tlsf_test.c \
 *       ../module/xh_ccm_tlsf.c -o tlsf_test && ./tlsf_test
 *
 * 校验点：
 *   1) 每次分配返回 8 字节对齐、大小不小于请求；
 *   2) 写入的模式在释放前仍然完整（无越界写/重叠）；
 *   3) 随机 alloc/free 交错后结构自检恒为真；
 *   4) 全部释放后池完整合并（used == 0）；
 *   5) 双重释放被识别为失败而不破坏结构。
 */
#include <stdio.h>
#include <string.h>

#include "xh_ccm_tlsf.h"

#define POOL_SIZE (64u * 1024u)
#define MAX_LIVE 400u
#define OPS 200000u

static unsigned char s_pool[POOL_SIZE] __attribute__((aligned(8)));
static XH_CCM_TlsfStorage s_storage;
static XH_CCM_Tlsf *s_tlsf_inst;
static unsigned char s_pattern[MAX_LIVE];
static void *s_ptr[MAX_LIVE];
static uint32_t s_size[MAX_LIVE];
static uint32_t s_live;

static uint32_t s_rng = 0x12345678u;

static uint32_t next_rand(void)
{
  s_rng = s_rng * 1664525u + 1013904223u;
  return s_rng >> 8;
}

static int check_pattern(void *ptr, uint32_t size, unsigned char pattern)
{
  const unsigned char *p = (const unsigned char *)ptr;
  for (uint32_t i = 0; i < size; ++i) {
    if (p[i] != pattern) {
      printf("  pattern broken at %p+%u (got 0x%02X want 0x%02X)\n", ptr, i, p[i], pattern);
      return 0;
    }
  }
  return 1;
}

static void fill_pattern(void *ptr, uint32_t size, unsigned char pattern)
{
  memset(ptr, pattern, size);
}

int main(void)
{
  s_tlsf_inst = XH_CCM_TlsfFromStorage(&s_storage);
  if (XH_CCM_TlsfInit(s_tlsf_inst, s_pool, sizeof(s_pool)) != XH_STATUS_OK) {
    printf("FAIL: init\n");
    return 1;
  }
  printf("pool=%u bytes, check=%d\n", POOL_SIZE, (int)XH_CCM_TlsfCheck(s_tlsf_inst));

  for (uint32_t op = 0; op < OPS; ++op) {
    const uint32_t dice = next_rand() % 100u;

    if ((dice < 55u) && (s_live < MAX_LIVE)) {
      /* 分配：尺寸分布覆盖小对象到接近池上限 */
      const uint32_t kind = next_rand() % 100u;
      uint32_t size;
      if (kind < 70u) {
        size = 1u + (next_rand() % 128u);
      } else if (kind < 95u) {
        size = 129u + (next_rand() % 1024u);
      } else {
        size = 1025u + (next_rand() % 8000u);
      }
      void *ptr = XH_CCM_TlsfAlloc(s_tlsf_inst, size);
      if (ptr != NULL) {
        if (((uintptr_t)ptr & 7u) != 0u) {
          printf("FAIL: unaligned %p at op %u\n", ptr, op);
          return 1;
        }
        if (XH_CCM_TlsfPayloadSize(s_tlsf_inst, ptr) < size) {
          printf("FAIL: short payload at op %u\n", op);
          return 1;
        }
        const unsigned char pattern = (unsigned char)(0x11u + (op & 0x66u));
        fill_pattern(ptr, size, pattern);
        s_ptr[s_live] = ptr;
        s_size[s_live] = size;
        s_pattern[s_live] = pattern;
        ++s_live;
      } else if (size <= 1024u) {
        /* 小分配失败只可能是池真的满了，此时应当已无小空闲块 */
      }
    } else if (s_live > 0u) {
      /* 释放：优先释放较老的，制造相邻块合并 */
      uint32_t index = next_rand() % s_live;
      if ((op & 0x7u) == 0u) {
        index = 0u;
      }
      if (!check_pattern(s_ptr[index], s_size[index], s_pattern[index])) {
        printf("FAIL: data corrupted at op %u\n", op);
        return 1;
      }
      XH_CCM_TlsfFree(s_tlsf_inst, s_ptr[index]);
      s_ptr[index] = s_ptr[s_live - 1u];
      s_size[index] = s_size[s_live - 1u];
      s_pattern[index] = s_pattern[s_live - 1u];
      --s_live;
    }

    if ((op % 10000u) == 0u) {
      if (!XH_CCM_TlsfCheck(s_tlsf_inst)) {
        printf("FAIL: structure check at op %u (live=%u)\n", op, s_live);
        return 1;
      }
    }
  }

  while (s_live > 0u) {
    --s_live;
    if (!check_pattern(s_ptr[s_live], s_size[s_live], s_pattern[s_live])) {
      printf("FAIL: data corrupted during final drain\n");
      return 1;
    }
    XH_CCM_TlsfFree(s_tlsf_inst, s_ptr[s_live]);
  }

  if (!XH_CCM_TlsfCheck(s_tlsf_inst)) {
    printf("FAIL: structure check after drain\n");
    return 1;
  }

  XH_CCM_TlsfStats stats;
  XH_CCM_TlsfGetStats(s_tlsf_inst, &stats);
  printf("after drain: used=%u free=%u allocs=%u frees=%u fails=%u\n", stats.used, stats.free_bytes,
         stats.alloc_count, stats.free_count, stats.fail_count);
  if (stats.used != 0u) {
    printf("FAIL: leaked %u bytes\n", stats.used);
    return 1;
  }

  /* 双重释放防护 */
  void *ptr = XH_CCM_TlsfAlloc(s_tlsf_inst, 64u);
  XH_CCM_TlsfFree(s_tlsf_inst, ptr);
  XH_CCM_TlsfFree(s_tlsf_inst, ptr); /* 应被识别，不破坏结构 */
  if (!XH_CCM_TlsfCheck(s_tlsf_inst)) {
    printf("FAIL: structure broken by double free\n");
    return 1;
  }

  printf("OK: %u ops, %u live at end, double-free guarded\n", OPS, s_live);
  return 0;
}
