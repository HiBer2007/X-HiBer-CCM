# 快速开始

## 1. 引入

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-CCM.git submodules/X-HiBer-CCM
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-CCM)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_ccm)
```

## 2. 配置链接脚本（静态放置需要）

在 `STM32F407xx_FLASH.ld` 的 `MEMORY` 之后、`SECTIONS` 里加入：

```ld
  .xh_ccm (NOLOAD) :
  {
    . = ALIGN(8);
    _sxh_ccm = .;
    *(.xh_ccm)
    *(.xh_ccm*)
    . = ALIGN(8);
    _exh_ccm = .;
  } >CCMRAM
```

`CCMRAM` 区域 CubeMX 生成的脚本里已有（`0x10000000`，64 KB）。
**必须是 `NOLOAD`**：CCM 段的初值不会被启动代码搬运。

已提供现成片段：[`ld/xh_ccm_stm32f4.ldi`](../ld/xh_ccm_stm32f4.ldi)。

## 3. 运行期分配

```c
#include "xh_ccm.h"

static XH_CCM_Stats s_stats;

void App_Init(void)
{
  XH_CCM_Config cfg = {
      .pool_mem = nullptr,   /* 使用 .xh_ccm 段 */
      .pool_size = 0,        /* 整段 */
      .name = "main",
  };
  if (XH_CCM_v1_Init(&cfg) != XH_STATUS_OK) {
    /* 处理失败：通常是链接脚本没配好 */
  }
}

void App_Use(void)
{
  uint8_t *buf = (uint8_t *)XH_CCM_v1_AllocAligned(256, 8);
  if (buf == nullptr) {
    /* 池已满 */
    return;
  }
  XH_CCM_v1_Free(buf);

  XH_CCM_v1_GetStats(&s_stats);   /* 观察 used / peak / fail_count */
}
```

## 4. 编译期静态放置

```c
#include "xh_ccm.h"

/* 放进 .xh_ccm 段，NOLOAD */
XH_CCM_DEFINE(XH_Base_ByteRing, g_can_rx_ring);

void App_Init(void)
{
  static uint8_t ring_mem[1024];   /* 若想连缓冲一起放进 CCM，也可 XH_CCM_DEFINE 数组 */
  XH_Base_ByteRingInit(&g_can_rx_ring, ring_mem, sizeof(ring_mem));
}
```

## 5. 线程栈放入 CCM

提供强符号覆盖 Base 的弱钩子：

```c
#include "xh_ccm.h"

void *XH_OS_AllocThreadStack(uint32_t size)
{
  return XH_CCM_v1_Alloc(size);   /* 返回 nullptr 时 RTOS 会退回堆分配 */
}
```

然后创建线程时：

```c
XH_OS_ThreadCfg cfg = {
    .name = "app",
    .stack_size = 1024,
    .priority = XH_OS_PRIO_NORMAL,
    .stack_in_ccm = true,      /* 仅 CMSIS_V2 后端生效 */
};
```

## 6. 统计与自检

```c
XH_CCM_Stats st;
XH_CCM_v1_GetStats(&st);
/* st.used / st.peak / st.free_bytes / st.fail_count */

bool in_ccm = XH_CCM_v1_IsCCM(ptr);   /* 其他库用它断言"DMA 缓冲不得入 CCM" */
```

## 7. 常见问题

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| `XH_CCM_v1_Init` 返回 `XH_STATUS_INIT_ERR` | 链接脚本没有 `.xh_ccm` 段，或段大小为 0 | 按第 2 节补段落 |
| 分配成功但数据异常 | 段被写成 `AT> FLASH`（会搬运初值）| 改成 `(NOLOAD)` |
| DMA 收发数据全错 | DMA 缓冲落在了 CCM | 把 DMA 缓冲移到主 RAM（`.bss`/静态数组） |
| `Alloc` 全返回 `nullptr` | 池未初始化，或池已被占满 | 先 `XH_CCM_v1_Init`，再看 `fail_count` |
