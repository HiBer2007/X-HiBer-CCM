/**
 * @file    xh_ccm.cpp
 * @brief   X-HiBer-CCM 模块层：内存池管理与分配器。
 *
 * M0 阶段：接口骨架，所有操作返回 XH_STATUS_NOT_SUPPORT。
 * M1 阶段：接入 TLSF 分配器 + .xh_ccm 段，实现全部接口。
 */
#include "xh_ccm.hpp"

#include "xh_ccm_bsp.h"

const char *XH_CCM_Version(void)
{
  return "0.1.0";
}

XH_Status XH_CCM_Init(const XH_CCM_Config *cfg)
{
  (void)cfg;
  return XH_STATUS_NOT_SUPPORT;
}

XH_Status XH_CCM_Start(void)
{
  return XH_STATUS_NOT_SUPPORT;
}

void *XH_CCM_Alloc(uint32_t size)
{
  (void)size;
  return nullptr;
}

void *XH_CCM_AllocAligned(uint32_t size, uint32_t align)
{
  (void)size;
  (void)align;
  return nullptr;
}

void XH_CCM_Free(void *ptr)
{
  (void)ptr;
}

bool XH_CCM_IsCCM(const void *ptr)
{
  return XH_CCM_BSP_IsCCM(ptr);
}

XH_Status XH_CCM_GetStats(XH_CCM_Stats *out)
{
  if (out == nullptr) {
    return XH_STATUS_PTR_NULL;
  }
  *out = XH_CCM_Stats{};
  return XH_STATUS_NOT_SUPPORT;
}
