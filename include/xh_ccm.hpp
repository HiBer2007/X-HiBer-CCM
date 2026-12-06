/**
 * @file    xh_ccm.hpp
 * @brief   X-HiBer-CCM 的 C++ 推荐接口。
 *
 * 两种使用方式：
 *   1) 运行期分配：XH_CCM_Init() 之后 XH_CCM_Alloc() / XH_CCM_Free()；
 *   2) 编译期静态放置：XH_CCM_DEFINE(...) 把对象放进 .xh_ccm 段。
 *
 * 注意：CCM 段是 NOLOAD（启动时不搬运初值），放进来的对象必须是未初始化数据。
 */
#ifndef XH_CCM_HPP
#define XH_CCM_HPP

#include "xh_ccm_c.h"

/** @brief CCM 数据段名（链接脚本需提供同名输出段）。 */
#define XH_CCM_SECTION_NAME ".xh_ccm"

/**
 * @brief 在 CCM 中静态定义一个对象。
 * @param type 类型
 * @param name 变量名
 *
 * 例：XH_CCM_DEFINE(XH_Base_ByteRing, g_can_rx_ring);
 */
#define XH_CCM_DEFINE(type, name) \
  static XH_SECTION(XH_CCM_SECTION_NAME) XH_ALIGNAS(8) type name

/**
 * @brief CCM 对象的作用域生命周期助手（M1 起实现）。
 */
class XH_CCM_Block {
 public:
  XH_CCM_Block() : ptr_(nullptr) {}
  explicit XH_CCM_Block(uint32_t size) : ptr_(XH_CCM_Alloc(size)) {}
  ~XH_CCM_Block() { Release(); }

  XH_CCM_Block(const XH_CCM_Block &) = delete;
  XH_CCM_Block &operator=(const XH_CCM_Block &) = delete;

  XH_CCM_Block(XH_CCM_Block &&other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }

  void *Allocate(uint32_t size) {
    Release();
    ptr_ = XH_CCM_Alloc(size);
    return ptr_;
  }

  void Release() {
    if (ptr_ != nullptr) {
      XH_CCM_Free(ptr_);
      ptr_ = nullptr;
    }
  }

  void *Data() const { return ptr_; }
  explicit operator bool() const { return ptr_ != nullptr; }

 private:
  void *ptr_;
};

#endif /* XH_CCM_HPP */
