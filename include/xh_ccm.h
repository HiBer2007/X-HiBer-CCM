/**
 * @file    xh_ccm.h
 * @brief   X-HiBer-CCM 的 C ABI 接口（C 程序直接可用）。
 *
 * CCM（Core-Coupled Memory，STM32F4 上为 0x10000000 起的 64 KB）：
 *   - 零等待周期访问，适合高频读写的表、环、协议重组缓冲；
 *   - 只有 CPU 能访问，DMA 控制器到不了，DMA 缓冲严禁放这里；
 *   - 本库同时提供编译期静态放置与运行期分配两种方式。
 */
#ifndef XH_CCM_C_H
#define XH_CCM_C_H

#include "xh_def.h"
#include "xh_os.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 运行期分配器配置。 */
typedef struct XH_CCM_Config {
  void *pool_mem;      /**< 内存池起点；nullptr 表示使用链接脚本导出的 CCM 段 */
  uint32_t pool_size;  /**< 池大小；0 表示使用整个可用段 */
  const char *name;    /**< 池名（统计/日志用），可为 nullptr */
  /**
   * @brief 运行期块带占用者记录头（默认开启）。
   *        每块前置 16B 记录（magic + 占用者名 + 请求大小），XH_CCM_v1_Walk
   *        据此枚举占用者；Free 校验 magic，误释放/越界写头会被拒绝。
   *        置 false 换零开销（Walk 仍可用，但 tag 为空）。
   */
  bool tagged;
} XH_CCM_Config;

/** @brief 分配统计。 */
typedef struct XH_CCM_Stats {
  uint32_t capacity;    /**< 池总容量（字节） */
  uint32_t used;        /**< 当前已分配（字节，含元数据） */
  uint32_t peak;        /**< 历史峰值（字节） */
  uint32_t free_bytes;  /**< 当前空闲（字节） */
  uint32_t alloc_count; /**< 成功分配次数 */
  uint32_t free_count;  /**< 释放次数 */
  uint32_t fail_count;  /**< 失败次数 */
} XH_CCM_Stats;

/** @brief 初始化运行期分配器（在 RTOS 启动前调用）。 */
XH_Status XH_CCM_v1_Init(const XH_CCM_Config *cfg);

/** @brief 启动阶段（有 RTOS 时创建内部锁；无 RTOS 时为空操作）。 */
XH_Status XH_CCM_v1_Start(void);

/** @brief 分配 size 字节（首次适应/TLSF，O(1)）。 */
void *XH_CCM_v1_Alloc(uint32_t size);

/**
 * @brief 分配并登记占用者名（tagged 池模式）。
 *        tag 必须是持久字符串（推荐字符串字面量）；只存指针不拷贝。
 *        XH_CCM_v1_Walk / 调试器据此看到"这块是谁的"。
 */
void *XH_CCM_v1_AllocTagged(uint32_t size, const char *tag);

/** @brief 分配并对齐到 align 字节（align 必须是 2 的幂）。 */
void *XH_CCM_v1_AllocAligned(uint32_t size, uint32_t align);

/** @brief 对齐分配 + 登记占用者名。 */
void *XH_CCM_v1_AllocAlignedTagged(uint32_t size, uint32_t align, const char *tag);

/** @brief 释放。ptr 为 nullptr 时为空操作。 */
void XH_CCM_v1_Free(void *ptr);

/**
 * @brief 分配，满池显式报错而不是只给空指针。
 * @return XH_STATUS_OK 成功（*out 有效）；XH_STATUS_NO_MEM 池满（并触发
 *         OnPoolExhausted 钩子）；其余为参数/状态错误。
 */
XH_Status XH_CCM_v1_TryAlloc(uint32_t size, void **out);

/** @brief 同 TryAlloc，并登记占用者名。 */
XH_Status XH_CCM_v1_TryAllocTagged(uint32_t size, const char *tag, void **out);

/**
 * @brief 当前利用率（0..100，used/capacity 向下取整）。
 *        与 GetStats 的 used/capacity 字段配套：字节粒度看统计，
 *        百分比粒度用它做监控与告警阈值。
 */
XH_Status XH_CCM_v1_Usage(uint32_t *percent_out);

/**
 * @brief 池耗尽钩子（弱符号，应用可覆盖做日志/告警/降级）。
 *        任何分配路径发现池满时调用，参数为本次请求的大小与占用者名。
 *        默认实现为空操作；在中断与线程上下文都可能被调，务必短小。
 */
void XH_CCM_v1_OnPoolExhausted(uint32_t size, const char *tag);

/**
 * @brief 把函数放进 CCM 指令段（`.xh_ccm_code`）。
 *
 * 该段的 VMA 在 CCM、LMA 在 Flash，`XH_CCM_v1_Init()` 启动时整段搬入 CCM。
 * 因为是链接段，链接器会把段内地址全部解析成 CCM 地址，函数之间的 `bl`
 * 相对分支天然正确——不像运行期 `XH_CCM_v1_LoadCode()` 只适用于自包含函数。
 *
 * 用法：`XH_CCM_CODE int FastAdd(int a, int b) { return a + b; }`
 * @note 加 `noinline` 防止被内联掉导致段为空。
 */
#ifndef XH_CCM_CODE_EXEC
/*! 目标芯片的 CCM 能否被取指。**STM32F4 为 0**：CCM 只挂 D-bus，
    从 0x10000000 取指会直接 HardFault（已在 RM C 板上实测确认）。
    可执行 CCM/ITCM 的系列（如 H7 的 ITCM）可把本宏置 1。 */
#define XH_CCM_CODE_EXEC 0
#endif

#if XH_CCM_CODE_EXEC
#define XH_CCM_CODE __attribute__((section(".xh_ccm_code"), noinline))
#else
/* 不可执行：函数留在 Flash，标记退化为空，保证代码可移植 */
#define XH_CCM_CODE
#endif

/** @brief CCM 指令段的字节数（0 表示没有标记任何函数）。 */
uint32_t XH_CCM_v1_CodeSize(void);

/** @brief CCM 指令段的起始地址（0 表示链接脚本未提供该段）。 */
void *XH_CCM_v1_CodeBase(void);
/** @brief 指针是否落在 CCM 地址域内。 */
bool XH_CCM_v1_IsCCM(const void *ptr);

/**
 * @brief 命名静态块（XH_CCM_DEFINE / XH_CCM_DEFINE_BYTES）实际占用的字节数。
 *        链接片段导出 _sxh_ccm/_exh_ccm；未使用片段的工程返回 0。
 *        这就是 CCM 的真实链接期占用——与运行期池统计相加即为总占用。
 */
uint32_t XH_CCM_v1_StaticUsed(void);

/** @brief 一个运行期占用块的描述（XH_CCM_v1_Walk 枚举出）。 */
typedef struct XH_CCM_BlockInfo {
  void *ptr;          /**< 用户指针 */
  uint32_t size;      /**< 用户请求的字节数（不含记录头） */
  const char *tag;    /**< 占用者名；未命名分配为 nullptr */
} XH_CCM_BlockInfo;

/** @brief 占用枚举回调；返回后 info 失效。 */
typedef void (*XH_CCM_WalkFn)(void *ctx, const XH_CCM_BlockInfo *info);

/**
 * @brief 枚举池内所有**当前存活**的运行期分配块（物理顺序）。
 *        O(n)，临界区内执行，回调务必短。
 */
XH_Status XH_CCM_v1_Walk(XH_CCM_WalkFn fn, void *ctx);

/** @brief 读取统计。 */
XH_Status XH_CCM_v1_GetStats(XH_CCM_Stats *out);

/**
 * @brief 把 Flash 里的机器码搬到 CCM 并返回可直接调用的入口。
 *
 * CCM 挂在 CPU 总线上、零等待，把热点函数体搬到 CCM 执行可显著减少取指停顿。
 * 拷贝完成后执行 DSB/ISB 屏障，返回的指针已置 Thumb 位，可直接当函数指针调用。
 *
 * @param flash_src 源地址（Flash 中的函数首地址）
 * @param size      字节数（须覆盖整段代码，含其字面量池）
 * @param ccm_code  输出：CCM 中的可执行入口
 *
 * @note 被搬运的函数**不能包含对其它函数的 PC 相对分支**（`bl` 的偏移相对 PC，
 *       搬走后会失效）。自包含的热点函数（纯计算、无外部调用）可直接用；
 *       需要整段代码迁移时，改用链接脚本 `.xh_ccm_code` 段方案（见 README）。
 * @note 分配的 CCM 内存不会自动释放，重复加载同一函数会重复占用。
 */
XH_Status XH_CCM_v1_LoadCode(const void *flash_src, uint32_t size, void **ccm_code);

/** @brief 版本字符串。 */
const char *XH_CCM_v1_Version(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* XH_CCM_C_H */
