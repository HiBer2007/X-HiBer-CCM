# X-HiBer-CCM

**通用 CCM（Core-Coupled Memory）内存管理库**：把高频读写的数据放到零等待内存上，并提供静态放置 + 运行期分配两种方式。
与通讯无关，凡是想让热数据（状态机、缓存、环形缓冲、协议表）跑在 CCM 的 STM32 工程都可直接用。

## 特性

- **两种放置方式**
  - 编译期：链接脚本里划出 `.xh_ccm`（NOLOAD）段，对象直接落位，零开销；
  - 运行期：`XH_CCM_Init()` 后 `XH_CCM_Alloc()` / `XH_CCM_Free()`，TLSF 分配器，分配/释放 O(1)，碎片可控。
- **多命名池**：按用途隔离（例如某张表、某类缓冲），互不挤占。
- **统计可观测**：容量 / 已用 / 峰值 / 失败次数，便于上板压测。
- **地址域自检**：`XH_CCM_IsCCM()` / `XH_CCM_BSP_IsCCM()` 供调用方做「这块内存能不能给 DMA 用」的断言。
- 只依赖 `X-HiBer-Base`（状态码、OS 抽象），不依赖任何通讯库。

## 快速开始

```cmake
add_subdirectory(submodules/X-HiBer-Base)
add_subdirectory(submodules/X-HiBer-CCM)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_ccm)
```

```c
#include "xh_ccm.h"

void App_Init(void)
{
  XH_CCM_Config cfg = {
      .pool_mem = nullptr,   /* 用链接脚本导出的 .xh_ccm 段 */
      .pool_size = 0,
      .name = "app",
  };
  XH_CCM_Init(&cfg);
}

uint8_t *buf = XH_CCM_Alloc(512);
```

## 重要约束

| 约束 | 说明 |
| --- | --- |
| **DMA 到不了 CCM** | CCM 只挂在 CPU 总线上（F4 的 DMA 控制器只能访问 0x2000_0000 起的 SRAM）。DMA 收发缓冲必须放主 RAM |
| NOLOAD 段 | CCM 段在启动时不被搬运，里面的对象不能依赖初值，必须显式初始化 |
| 容量 | STM32F407 为 64 KB；F303 为 8 KB；具体见芯片手册 |
| 线程栈 | 不参与 DMA，可以放 CCM；是否接入由上层决定 |

## 文档

| 文档 | 内容 |
| --- | --- |
| [docs/quickstart.md](docs/quickstart.md) | 链接脚本配置、静态放置、运行期分配、统计、常见问题 |

## 状态

`0.1.0`：接口已定稿，分配器与段放置实现已通过板上单测（容量 65536、峰值统计、全量释放后 used=0）。

## 许可

LGPL-3.0，见 [LICENSE](LICENSE)。
