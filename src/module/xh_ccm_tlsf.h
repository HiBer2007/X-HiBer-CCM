/**
 * @file    xh_ccm_tlsf.h
 * @brief   TLSF 分配器内部接口（X-HiBer-CCM 私有，不对外暴露）。
 */
#ifndef XH_CCM_TLSF_H
#define XH_CCM_TLSF_H

#include "xh_def.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief TLSF 分配器实例（调用方提供存储，不做动态分配）。 */
typedef struct XH_CCM_Tlsf XH_CCM_Tlsf;

/* 实例大小随指针宽度变化：32 位 1.2 KB，64 位（主机测试）2 KB */
#define XH_CCM_TLSF_INSTANCE_BYTES ((sizeof(void *) == 8u) ? 2048u : 1152u)

/**
 * @brief 分配器实例的存储。
 *
 * 用法：
 *   static XH_CCM_TlsfStorage s_storage;
 *   XH_CCM_Tlsf *t = XH_CCM_TlsfFromStorage(&s_storage);
 */
typedef union XH_CCM_TlsfStorage {
  uint32_t align_word;
  void *align_ptr;
  uint8_t bytes[XH_CCM_TLSF_INSTANCE_BYTES];
} XH_CCM_TlsfStorage;

/** @brief 把存储强转为分配器实例指针（等价于 reinterpret_cast）。 */
static inline XH_CCM_Tlsf *XH_CCM_TlsfFromStorage(XH_CCM_TlsfStorage *storage)
{
  return (XH_CCM_Tlsf *)storage;
}

/** @brief 分配统计。 */
typedef struct XH_CCM_TlsfStats {
  uint32_t capacity;    /**< 池总字节数 */
  uint32_t used;        /**< 已分配字节数（含块头） */
  uint32_t peak;        /**< 历史峰值 */
  uint32_t free_bytes;  /**< 空闲字节数 */
  uint32_t alloc_count; /**< 成功分配次数 */
  uint32_t free_count;  /**< 释放次数 */
  uint32_t fail_count;  /**< 失败次数 */
} XH_CCM_TlsfStats;

/** @brief 初始化：pool 必须保持有效直到不再使用该分配器。 */
XH_Status XH_CCM_TlsfInit(XH_CCM_Tlsf *t, void *pool, uint32_t size);

/** @brief 分配（8 字节对齐），失败返回 NULL。 */
void *XH_CCM_TlsfAlloc(XH_CCM_Tlsf *t, uint32_t size);

/** @brief 释放。 */
void XH_CCM_TlsfFree(XH_CCM_Tlsf *t, void *ptr);

/** @brief 已分配块的实际可用载荷大小。 */
uint32_t XH_CCM_TlsfPayloadSize(XH_CCM_Tlsf *t, void *ptr);

/** @brief 遍历回调：payload 为块的用户指针，bytes 为其可用字节数。 */
typedef void (*XH_CCM_TlsfWalkFn)(void *ctx, void *payload, uint32_t bytes);

/**
 * @brief 遍历池内所有**已分配**块（物理链顺序，跳过空闲块与哨兵）。
 *        O(n)，只读；配合上层记录头即可枚举占用者。
 */
void XH_CCM_TlsfWalk(const XH_CCM_Tlsf *t, XH_CCM_TlsfWalkFn fn, void *ctx);

/** @brief 读取统计。 */
XH_Status XH_CCM_TlsfGetStats(XH_CCM_Tlsf *t, XH_CCM_TlsfStats *out);

/**
 * @brief 结构一致性自检（调试用，O(n)）。
 *        校验物理链、prev_used 标志与总大小。
 */
bool XH_CCM_TlsfCheck(XH_CCM_Tlsf *t);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* XH_CCM_TLSF_H */
