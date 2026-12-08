# X-HiBer-CCM 快速开始

## 1. 引入

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-CCM.git submodules/X-HiBer-CCM
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-CCM)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_ccm)
```

可选缓存变量：`XH_CCM_LIB_TYPE`（`STATIC`/`OBJECT`）、`XH_HAL_VERSION`（`1`/`2`）。

## 2. 配置链接脚本

把 [`ld/xh_ccm_stm32f4.ldi`](../ld/xh_ccm_stm32f4.ldi) 的 `SECTIONS` 片段粘进
工程链接脚本；前提是 `MEMORY` 中已有 `CCMRAM` 区域（CubeMX 默认生成）：

```ld
CCMRAM (xrw) : ORIGIN = 0x10000000, LENGTH = 64K
```

三个输出段的分工：

| 段 | 用途 | 加载 |
| --- | --- | --- |
| `.xh_ccm` | `XH_CCM_DEFINE` 静态对象 | NOLOAD |
| `.xh_ccm_code` | `XH_CCM_CODE` 标记的函数 | VMA 在 CCM、LMA 在 Flash，`Init()` 时搬入 |
| `.xh_ccm_pool` | 剩余全部 CCM，运行期分配池 | NOLOAD |

未提供任何段时，库回退到芯片默认 CCM 区间（F407：64 KB @ `0x10000000`）。
`.xh_ccm` / `.xh_ccm_pool` 必须保持 NOLOAD：CCM 段初值不会被启动代码搬运。

## 3. 初始化（RTOS 启动前）

```c
#include "xh_ccm.h"

void App_Init(void)
{
  XH_CCM_Config cfg = {
      .pool_mem  = NULL,   /* NULL = 链接脚本导出的段 */
      .pool_size = 0,      /* 0 = 整个可用段 */
      .name      = "main",
  };
  if (XH_CCM_v1_Init(&cfg) != XH_STATUS_OK) {
    /* 失败排查：链接脚本未提供段、段不足 256 字节、pool_size 显式给错 */
  }
}
```

C++ 工程直接用权威接口 `XH::CCM::Pool::Init(nullptr)`，语义相同。

## 4. 两种放置方式

编译期静态放置（零开销）：

```c
XH_CCM_DEFINE(XH_Base_ByteRing, g_can_rx_ring);   /* 落入 .xh_ccm，NOLOAD */

void App_Init(void)
{
  static uint8_t ring_mem[1024];
  XH_Base_ByteRingInit(&g_can_rx_ring, ring_mem, sizeof(ring_mem));
}
```

运行期分配（线程与 ISR 均可调用）：

```c
uint8_t *buf = (uint8_t *)XH_CCM_v1_Alloc(512);
/* 或 32 字节对齐：XH_CCM_v1_AllocAligned(512, 32); */
XH_CCM_v1_Free(buf);
```

## 5. 统计与自检

```c
XH_CCM_Stats st;
XH_CCM_v1_GetStats(&st);
/* st.capacity / st.used / st.peak / st.free_bytes / st.fail_count */

bool ok_for_dma = !XH_CCM_v1_IsCCM(buf);   /* DMA 缓冲必须满足此断言 */
```

## 6. 常见问题

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| `XH_CCM_v1_Init` 返回 `XH_STATUS_INIT_ERR` / `XH_STATUS_SIZE_ERR` | 链接脚本没有 CCM 段或段小于 256 字节 | 按第 2 节补段落；或显式传 `pool_mem` / `pool_size` |
| 分配成功但数据异常 | 段写成了 `AT> FLASH`（期望搬运初值） | 改回 `(NOLOAD)`，对象显式初始化 |
| DMA 收发数据全错/恒为零 | DMA 缓冲落在了 CCM | DMA 缓冲移到主 RAM（`.bss` / 静态数组） |
| `Alloc` 恒返回 `nullptr` | 池未 `Init`，或已耗尽 | 先初始化；再看 `fail_count` 与 `used/peak` |
| `AllocAligned` 偶发失败 | 对齐映射表（8 条）占满 | 减少并存的对齐分配，或复用同一块 |
