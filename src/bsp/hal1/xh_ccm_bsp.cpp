/**
 * @file    xh_ccm_bsp.cpp
 * @brief   X-HiBer-CCM 的 BSP 层（HAL1）：CCM 地址域与链接片段。
 *
 * 唯一允许出现芯片/链接器细节的地方。
 * 链接脚本可提供 _sxh_ccm / _exh_ccm 两个符号（.xh_ccm 段的起止）；
 * 未提供时回退到按芯片系列给出的默认区间。
 */
#include "xh_ccm_bsp.h"

extern "C" {
/* 链接脚本符号：使用 .xh_ccm 段时需要提供 */
extern uint8_t _sxh_ccm[] __attribute__((weak));
extern uint8_t _exh_ccm[] __attribute__((weak));
}

namespace {

/** @brief 芯片默认 CCM 区间（链接脚本未提供符号时的回退）。 */
#if defined(STM32F407xx) || defined(STM32F405xx) || defined(STM32F415xx) || \
    defined(STM32F417xx)
constexpr uintptr_t kDefaultCcmStart = 0x10000000u;
constexpr uint32_t kDefaultCcmSize = 64u * 1024u;
#elif defined(STM32F303xC) || defined(STM32F303xE) || defined(STM32F358xx) || \
    defined(STM32F398xx)
constexpr uintptr_t kDefaultCcmStart = 0x10000000u;
constexpr uint32_t kDefaultCcmSize = 8u * 1024u;
#else
constexpr uintptr_t kDefaultCcmStart = 0x10000000u;
constexpr uint32_t kDefaultCcmSize = 64u * 1024u;
#endif

}  // namespace

bool XH_CCM_BSP_IsCCM(const void *ptr)
{
  uintptr_t address = reinterpret_cast<uintptr_t>(ptr);
  void *start = nullptr;
  uint32_t size = 0u;
  if (XH_CCM_BSP_GetRegion(&start, &size) != XH_STATUS_OK) {
    return false;
  }
  const uintptr_t begin = reinterpret_cast<uintptr_t>(start);
  return (address >= begin) && (address < (begin + size));
}

XH_Status XH_CCM_BSP_GetRegion(void **start, uint32_t *size)
{
  if ((start == nullptr) || (size == nullptr)) {
    return XH_STATUS_PTR_NULL;
  }
  if ((_sxh_ccm != nullptr) && (_exh_ccm != nullptr)) {
    *start = _sxh_ccm;
    *size = static_cast<uint32_t>(_exh_ccm - _sxh_ccm);
    return XH_STATUS_OK;
  }
  *start = reinterpret_cast<void *>(kDefaultCcmStart);
  *size = kDefaultCcmSize;
  return XH_STATUS_OK;
}
