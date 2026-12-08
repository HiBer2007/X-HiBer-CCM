/**
 * @file    xh_ccm.cpp
 * @brief   X-HiBer-CCM 模块层：内存池管理、分配器封装、统计与地址域自检。
 *
 * 并发策略：分配/释放走短临界区（XH_OS_v1_CriticalEnter）。TLSF 的分配与释放
 * 都是 O(1)，临界区在微秒级，因此线程与 ISR 都可安全调用，也不需要依赖
 * XH_OS_Mutex 或 RTOS 是否已启动。
 */
#include "xh_ccm.hpp"

#include "xh_ccm_bsp.h"
#include "xh_ccm_tlsf.h"

#include <cstring>

/* 内部实现原型：C 兼容层（XH_CCM_*）只做转调，真正逻辑在下面的 Ccm* 函数里 */
static void *CcmAlloc(uint32_t size);
static void *CcmAllocAligned(uint32_t size, uint32_t align);
static void CcmFree(void *ptr);
static XH_Status CcmInit(const XH_CCM_Config *cfg);
static XH_Status CcmStart(void);
static bool CcmIsCCM(const void *ptr);
static XH_Status CcmGetStats(XH_CCM_Stats *out);
static XH_Status CcmLoadCode(const void *flash_src, uint32_t size, void **ccm_code);
static uint32_t CcmCodeSize(void);
static void *CcmCodeBase(void);
static const char *CcmVersion(void);

namespace {

/* 当前只支持单个默认池；多命名池在需要时扩展成数组。 */
struct XH_CCM_PoolState {
  XH_CCM_TlsfStorage storage;
  XH_CCM_Tlsf *tlsf;
  void *region_start;
  uint32_t region_size;
  bool initialized;
  char name[16];

  /* 对齐分配的"对齐指针 -> 原始块指针"映射（最多 8 条，够用且零动态分配） */
  struct {
    void *aligned;
    void *raw;
  } aligned_map[8];
};

XH_CCM_PoolState s_pool;

void CopyName(char *dst, uint32_t cap, const char *src)
{
  uint32_t i = 0u;
  if ((dst == nullptr) || (cap == 0u)) {
    return;
  }
  if (src != nullptr) {
    for (; (i + 1u) < cap && src[i] != '\0'; ++i) {
      dst[i] = src[i];
    }
  }
  dst[i] = '\0';
}

}  // namespace

XH_Status CcmLoadCode(const void *flash_src, uint32_t size, void **ccm_code)
{
  if ((flash_src == nullptr) || (size == 0u) || (ccm_code == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  *ccm_code = nullptr;
  /* 32 字节对齐：F4 的 Flash 取指按 128 位（16 字节）预取，
     CCM 虽无等待态，按 32 字节对齐可保证一次装载不被拆到两个总线周期。 */
  void *dst = CcmAllocAligned(size, 32u);
  if (dst == nullptr) {
    return XH_STATUS_NO_MEM;
  }
  std::memcpy(dst, flash_src, size);
  /* 拷贝完成后必须等写缓冲落地、并刷新流水线，否则可能取到旧指令 */
  __asm volatile ("dsb 0xF" ::: "memory");
  __asm volatile ("isb 0xF" ::: "memory");
  /* Thumb 状态：入口地址最低位置 1 */
  *ccm_code = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(dst) | 1u);
  return XH_STATUS_OK;
}

const char *CcmVersion(void)
{
  return "0.1.0";
}

/* 链接脚本提供的 CCM 指令段边界（主机测试时不存在，弱符号为 0） */
extern "C" {
extern uint32_t _sxh_ccm_code[] __attribute__((weak));
extern uint32_t _exh_ccm_code[] __attribute__((weak));
extern uint32_t _sixh_ccm_code[] __attribute__((weak));
/* 命名静态块边界（ld/xh_ccm.ld 导出） */
extern uint8_t _sxh_ccm[] __attribute__((weak));
extern uint8_t _exh_ccm[] __attribute__((weak));
}

namespace {

/** 把 .xh_ccm_code 段从 Flash 搬到 CCM，并保证搬运完成后才可能取指。
 *  搬运本体是 ASM（xh_ccm_init.s，无 libc 依赖）；未编入时走弱默认 C 版本。 */
void LoadCodeSection(void)
{
  if ((_sxh_ccm_code == nullptr) || (_exh_ccm_code == nullptr) || (_sixh_ccm_code == nullptr)) {
    return;
  }
  const uintptr_t size = reinterpret_cast<uintptr_t>(_exh_ccm_code) -
                         reinterpret_cast<uintptr_t>(_sxh_ccm_code);
  if (size == 0u) {
    return;
  }
  XH_CCM_BSP_CopyCodeSection(_sxh_ccm_code, _sixh_ccm_code, size);
  __asm volatile ("dsb 0xF" ::: "memory");
  __asm volatile ("isb 0xF" ::: "memory");
}

}  // namespace

uint32_t CcmStaticUsed(void)
{
  if ((_sxh_ccm == nullptr) || (_exh_ccm == nullptr)) {
    return 0u;
  }
  const uintptr_t used = reinterpret_cast<uintptr_t>(_exh_ccm) -
                         reinterpret_cast<uintptr_t>(_sxh_ccm);
  return static_cast<uint32_t>(used);
}

uint32_t CcmCodeSize(void)
{
  if ((_sxh_ccm_code == nullptr) || (_exh_ccm_code == nullptr)) {
    return 0u;
  }
  return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_exh_ccm_code) -
                               reinterpret_cast<uintptr_t>(_sxh_ccm_code));
}

void *CcmCodeBase(void)
{
  return (_sxh_ccm_code == nullptr) ? nullptr : static_cast<void *>(_sxh_ccm_code);
}
XH_Status CcmInit(const XH_CCM_Config *cfg)
{
  LoadCodeSection();
  void *region = nullptr;
  uint32_t region_size = 0u;

  if ((cfg != nullptr) && (cfg->pool_mem != nullptr) && (cfg->pool_size != 0u)) {
    region = cfg->pool_mem;
    region_size = cfg->pool_size;
  } else {
    /* 链接脚本导出的 .xh_ccm 段，或芯片默认 CCM 区间（由 BSP 决定） */
    if (XH_CCM_BSP_GetRegion(&region, &region_size) != XH_STATUS_OK) {
      return XH_STATUS_INIT_ERR;
    }
  }

  if ((region == nullptr) || (region_size < 256u)) {
    return XH_STATUS_SIZE_ERR;
  }

  s_pool.tlsf = XH_CCM_TlsfFromStorage(&s_pool.storage);
  const XH_Status status = XH_CCM_TlsfInit(s_pool.tlsf, region, region_size);
  if (status != XH_STATUS_OK) {
    s_pool.initialized = false;
    return status;
  }

  s_pool.region_start = region;
  s_pool.region_size = region_size;
  s_pool.initialized = true;
  for (uint32_t i = 0u; i < 8u; ++i) {
    s_pool.aligned_map[i].aligned = nullptr;
    s_pool.aligned_map[i].raw = nullptr;
  }
  CopyName(s_pool.name, static_cast<uint32_t>(sizeof(s_pool.name)),
           (cfg != nullptr) ? cfg->name : nullptr);
  return XH_STATUS_OK;
}

XH_Status CcmStart(void)
{
  /* 分配器不依赖 RTOS 对象，Start 阶段无需动作 */
  return s_pool.initialized ? XH_STATUS_OK : XH_STATUS_STATE_ERR;
}

void *CcmAlloc(uint32_t size)
{
  if ((!s_pool.initialized) || (size == 0u)) {
    return nullptr;
  }
  const uint32_t token = XH_OS_v1_CriticalEnter();
  void *ptr = XH_CCM_TlsfAlloc(s_pool.tlsf, size);
  XH_OS_v1_CriticalExit(token);
  return ptr;
}

void *CcmAllocAligned(uint32_t size, uint32_t align)
{
  if ((!s_pool.initialized) || (size == 0u)) {
    return nullptr;
  }
  if (align <= 8u) {
    return CcmAlloc(size);
  }
  if (!XH_IsPow2(align)) {
    return nullptr;
  }
  /* 多申请 align 字节，取内部对齐地址，并把映射关系记进小表 */
  const uint32_t token = XH_OS_v1_CriticalEnter();
  void *raw = XH_CCM_TlsfAlloc(s_pool.tlsf, size + align);
  if (raw == nullptr) {
    XH_OS_v1_CriticalExit(token);
    return nullptr;
  }
  const uintptr_t raw_addr = reinterpret_cast<uintptr_t>(raw);
  const uintptr_t aligned_addr = (raw_addr + (align - 1u)) & ~static_cast<uintptr_t>(align - 1u);
  void *aligned = reinterpret_cast<void *>(aligned_addr);

  int32_t slot = -1;
  for (uint32_t i = 0u; i < 8u; ++i) {
    if (s_pool.aligned_map[i].aligned == nullptr) {
      slot = static_cast<int32_t>(i);
      break;
    }
  }
  if (slot < 0) {
    XH_CCM_TlsfFree(s_pool.tlsf, raw);
    XH_OS_v1_CriticalExit(token);
    return nullptr;
  }
  s_pool.aligned_map[slot].aligned = aligned;
  s_pool.aligned_map[slot].raw = raw;
  XH_OS_v1_CriticalExit(token);
  return aligned;
}

void CcmFree(void *ptr)
{
  if ((!s_pool.initialized) || (ptr == nullptr)) {
    return;
  }
  const uint32_t token = XH_OS_v1_CriticalEnter();
  void *raw = ptr;
  for (uint32_t i = 0u; i < 8u; ++i) {
    if (s_pool.aligned_map[i].aligned == ptr) {
      raw = s_pool.aligned_map[i].raw;
      s_pool.aligned_map[i].aligned = nullptr;
      s_pool.aligned_map[i].raw = nullptr;
      break;
    }
  }
  XH_CCM_TlsfFree(s_pool.tlsf, raw);
  XH_OS_v1_CriticalExit(token);
}

bool CcmIsCCM(const void *ptr)
{
  return XH_CCM_BSP_IsCCM(ptr);
}

XH_Status CcmGetStats(XH_CCM_Stats *out)
{
  if (out == nullptr) {
    return XH_STATUS_PTR_NULL;
  }
  if (!s_pool.initialized) {
    *out = XH_CCM_Stats{};
    return XH_STATUS_STATE_ERR;
  }
  XH_CCM_TlsfStats tlsf_stats;
  const uint32_t token = XH_OS_v1_CriticalEnter();
  const XH_Status status = XH_CCM_TlsfGetStats(s_pool.tlsf, &tlsf_stats);
  XH_OS_v1_CriticalExit(token);
  if (status != XH_STATUS_OK) {
    return status;
  }
  out->capacity = tlsf_stats.capacity;
  out->used = tlsf_stats.used;
  out->peak = tlsf_stats.peak;
  out->free_bytes = tlsf_stats.free_bytes;
  out->alloc_count = tlsf_stats.alloc_count;
  out->free_count = tlsf_stats.free_count;
  out->fail_count = tlsf_stats.fail_count;
  return XH_STATUS_OK;
}

// ===========================================================================
// 权威接口（C++）：XH::CCM::Pool
// ===========================================================================
namespace XH {
namespace CCM {

XH_Status Pool::Init(const XH_CCM_Config *cfg) { return CcmInit(cfg); }
XH_Status Pool::Start() { return CcmStart(); }

void *Pool::Alloc(uint32_t size) { return CcmAlloc(size); }
void *Pool::AllocAligned(uint32_t size, uint32_t align) { return CcmAllocAligned(size, align); }
void Pool::Free(void *ptr) { CcmFree(ptr); }

bool Pool::IsCCM(const void *ptr) { return CcmIsCCM(ptr); }
XH_Status Pool::Stats(XH_CCM_Stats *out) { return CcmGetStats(out); }
uint32_t Pool::StaticUsed() { return CcmStaticUsed(); }

XH_Status Pool::LoadCode(const void *flash_src, uint32_t size, void **ccm_code) {
  return CcmLoadCode(flash_src, size, ccm_code);
}

uint32_t Pool::CodeSize() { return CcmCodeSize(); }
void *Pool::CodeBase() { return CcmCodeBase(); }
const char *Pool::Version() { return CcmVersion(); }

}  // namespace CCM
}  // namespace XH

// ===========================================================================
// C 兼容层：只做转调
// ===========================================================================
extern "C" {

XH_Status XH_CCM_v1_Init(const XH_CCM_Config *cfg) { return XH::CCM::Pool::Init(cfg); }
XH_Status XH_CCM_v1_Start(void) { return XH::CCM::Pool::Start(); }
void *XH_CCM_v1_Alloc(uint32_t size) { return XH::CCM::Pool::Alloc(size); }
void *XH_CCM_v1_AllocAligned(uint32_t size, uint32_t align) {
  return XH::CCM::Pool::AllocAligned(size, align);
}
void XH_CCM_v1_Free(void *ptr) { XH::CCM::Pool::Free(ptr); }
bool XH_CCM_v1_IsCCM(const void *ptr) { return XH::CCM::Pool::IsCCM(ptr); }
uint32_t XH_CCM_v1_StaticUsed(void) { return XH::CCM::Pool::StaticUsed(); }
XH_Status XH_CCM_v1_GetStats(XH_CCM_Stats *out) { return XH::CCM::Pool::Stats(out); }
XH_Status XH_CCM_v1_LoadCode(const void *flash_src, uint32_t size, void **ccm_code) {
  return XH::CCM::Pool::LoadCode(flash_src, size, ccm_code);
}
uint32_t XH_CCM_v1_CodeSize(void) { return XH::CCM::Pool::CodeSize(); }
void *XH_CCM_v1_CodeBase(void) { return XH::CCM::Pool::CodeBase(); }
const char *XH_CCM_v1_Version(void) { return XH::CCM::Pool::Version(); }

}  // extern "C"
// ===========================================================================
// 对 X-HiBer-OS 的**软依赖供给**：OS 用弱符号声明这个钩子，
// 只有链接了本库时它才存在，OS 线程的 stack_in_ccm 才会真正拿到 CCM 栈。
// 没有本库时 OS 的弱默认实现返回 nullptr，自动退回 RTOS 堆——OS 照常工作。
// ===========================================================================
extern "C" {

volatile uint32_t g_ccm_thread_stack_last = 0u;
volatile uint32_t g_ccm_thread_stack_count = 0u;

void *XH_OS_v1_AllocThreadStack(uint32_t size)
{
  void *p = XH::CCM::Pool::AllocAligned(size, 8u);
  if (p != nullptr) {
    g_ccm_thread_stack_last = reinterpret_cast<uint32_t>(p);
    ++g_ccm_thread_stack_count;
  }
  return p;
}

}  // extern "C"