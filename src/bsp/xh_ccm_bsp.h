/**
 * @file    xh_ccm_bsp.h
 * @brief   X-HiBer-CCM BSP 内部接口（模块层与 HAL1/HAL2 后端之间的契约）。
 *
 * 该头文件不被上层应用包含；HAL1 与 HAL2 两个实现必须提供完全相同的符号。
 */
#ifndef XH_CCM_BSP_H
#define XH_CCM_BSP_H

#include "xh_ccm.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 指针是否落在 CCM 地址域内。 */
bool XH_CCM_BSP_IsCCM(const void *ptr);

/** @brief 取得 CCM 可用区间（链接脚本优先，否则按芯片默认值）。 */
XH_Status XH_CCM_BSP_GetRegion(void **start, uint32_t *size);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* XH_CCM_BSP_H */
