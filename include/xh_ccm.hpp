/**
 * @file    xh_ccm.hpp
 * @brief   X-HiBer-CCM 的 C++ 推荐接口。
 *
 * 两种使用方式：
 *   1) 运行期分配：XH_CCM_v1_Init() 之后 XH_CCM_v1_Alloc() / XH_CCM_v1_Free()；
 *   2) 编译期静态放置：XH_CCM_DEFINE(...) 把对象放进 .xh_ccm 段。
 *
 * 注意：CCM 段是 NOLOAD（启动时不搬运初值），放进来的对象必须是未初始化数据。
 */
#ifndef XH_CCM_HPP
#define XH_CCM_HPP

#include "xh_ccm.h"

/** @brief CCM 命名静态块段前缀（链接片段按 .xh_ccm.obj.* 逐块收集）。 */
#define XH_CCM_SECTION_NAME ".xh_ccm"

/**
 * @brief 在 CCM 中静态定义一个命名对象（每块独占一个输入段）。
 * @param type 类型
 * @param name 变量名（进段名，map/调试器里块块有名、尺寸精确）
 *
 * 例：XH_CCM_DEFINE(XH_Base_ByteRing, g_can_rx_ring);
 * @note CCM 段是 NOLOAD（启动不搬运初值），对象必须是未初始化数据。
 * @note 段被链接片段 KEEP，--gc-sections 不会误删。
 */
#define XH_CCM_DEFINE(type, name) \
  static XH_SECTION(".xh_ccm.obj." #name) XH_ALIGNAS(8) __attribute__((used)) type name

/**
 * @brief 在 CCM 中静态定义一个命名字节数组。
 * @param name 变量名（同上进段名）
 * @param size 字节数
 *
 * 例：XH_CCM_DEFINE_BYTES(g_filter_state, 4096);
 */
#define XH_CCM_DEFINE_BYTES(name, size) \
  static XH_SECTION(".xh_ccm.obj." #name) XH_ALIGNAS(8) __attribute__((used)) \
      uint8_t name[(size)]

/**
 * @brief CCM 对象的作用域生命周期助手（M1 起实现）。
 */
class XH_CCM_Block {
 public:
  XH_CCM_Block() : ptr_(nullptr) {}
  explicit XH_CCM_Block(uint32_t size) : ptr_(XH_CCM_v1_Alloc(size)) {}
  ~XH_CCM_Block() { Release(); }

  XH_CCM_Block(const XH_CCM_Block &) = delete;
  XH_CCM_Block &operator=(const XH_CCM_Block &) = delete;

  XH_CCM_Block(XH_CCM_Block &&other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }

  void *Allocate(uint32_t size) {
    Release();
    ptr_ = XH_CCM_v1_Alloc(size);
    return ptr_;
  }

  void Release() {
    if (ptr_ != nullptr) {
      XH_CCM_v1_Free(ptr_);
      ptr_ = nullptr;
    }
  }

  void *Data() const { return ptr_; }
  explicit operator bool() const { return ptr_ != nullptr; }

 private:
  void *ptr_;
};

namespace XH {
namespace CCM {
/** @brief 当前默认 API 版本；将来加 v2 时把 inline 从 v1 换成 v2 即可切换默认版本。 */
inline namespace v1 {

/** @brief CCM 分配器（权威接口；C 函数 XH_CCM_* 是它的浅封装）。 */
class Pool {
 public:
  /** @brief 初始化分配器；cfg 为 nullptr 时用链接脚本导出的 .xh_ccm 段。 */
  static XH_Status Init(const XH_CCM_Config *cfg = nullptr);
  static XH_Status Start();

  static void *Alloc(uint32_t size);
  /** @brief 分配并登记占用者名（tag 须为持久字符串，推荐字面量）。 */
  static void *AllocTagged(uint32_t size, const char *tag);
  static void *AllocAligned(uint32_t size, uint32_t align);
  static void *AllocAlignedTagged(uint32_t size, uint32_t align, const char *tag);
  static void Free(void *ptr);

  /** @brief 满池显式报错的分配（NO_MEM 而不是只给空指针）。 */
  static XH_Status TryAlloc(uint32_t size, void **out);
  static XH_Status TryAllocTagged(uint32_t size, const char *tag, void **out);

  /** @brief 当前利用率（0..100，used/capacity 向下取整）。 */
  static XH_Status Usage(uint32_t *percent_out);

  static bool IsCCM(const void *ptr);
  static XH_Status Stats(XH_CCM_Stats *out);

  /** @brief 命名静态块的链接期实际占用（字节；无链接片段的工程为 0）。 */
  static uint32_t StaticUsed();

  /** @brief 枚举当前存活的运行期分配块（占用者名、大小、指针）。 */
  static XH_Status Walk(XH_CCM_WalkFn fn, void *ctx);

  /** @brief 把 Flash 里的机器码搬到 CCM，返回可直接调用的入口。 */
  static XH_Status LoadCode(const void *flash_src, uint32_t size, void **ccm_code);

  /** @brief .xh_ccm_code 段字节数与起始地址（未启用时为 0 / nullptr）。 */
  static uint32_t CodeSize();
  static void *CodeBase();

  static const char *Version();
};

}  // namespace v1
}  // namespace CCM
}  // namespace XH
#endif /* XH_CCM_HPP */
