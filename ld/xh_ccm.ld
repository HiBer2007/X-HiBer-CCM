/* =============================================================================
 * X-HiBer-CCM 链接片段（由本仓库拥有，工程脚本 INCLUDE 即可）
 *
 * 使用方式（在工程 .ld 的 SECTIONS { } 内、CubeMX 原生段之后加一行）：
 *     INCLUDE "xh_ccm.ld"
 * 并让链接器能找到本文件（任选其一）：
 *     target_link_options(app PRIVATE -L${CCM_REPO}/ld)   # 推荐：单一事实源
 *     # 或把本文件复制到链接 CWD
 *
 * 前提：工程内存区里有名为 CCMRAM 的区（CubeMX 默认名）。改名工程请同步改本文件。
 *
 * 本片段提供三层 CCM 占用模型，占用率**按实际用量**计算：
 *   1) .xh_ccm_code —— CCM 指令段（VMA 在 CCM、LMA 在 Flash，Init 时整段搬运）；
 *   2) .xh_ccm      —— 命名静态块（XH_CCM_DEFINE / XH_CCM_DEFINE_BYTES）：
 *      每块一个输入段 .xh_ccm.obj.<名字>，KEEP + SORT_BY_NAME，map 与调试器里
 *      块块有名、尺寸精确；--gc-sections 不会误删；
 *   3) 运行期池     —— 只导出 _sxh_ccm_pool/_exh_ccm_pool 两个符号，
 *      **不再填充成一个 64K 大段**：map 只显示真实占用的静态块，
 *      池的真实用量由分配器统计（XH_CCM_v1_GetStats）给出。
 * ========================================================================== */

  /* ---- CCM 指令段（Flash 中存镜像，启动时由 XH_CCM_v1_Init 搬入） ---- */
  .xh_ccm_code :
  {
    . = ALIGN(4);
    _sxh_ccm_code = .;
    KEEP(*(.xh_ccm_code))
    KEEP(*(.xh_ccm_code*))
    . = ALIGN(4);
    _exh_ccm_code = .;
  } >CCMRAM AT> FLASH
  _sixh_ccm_code = LOADADDR(.xh_ccm_code);

  /* ---- 命名静态块：每块一个段，名字/尺寸进 map 与调试符号表 ---- */
  .xh_ccm (NOLOAD) :
  {
    . = ALIGN(8);
    _sxh_ccm = .;
    KEEP(*(SORT_BY_NAME(.xh_ccm.obj.*)))
    /* 兼容旧式整段放置（不推荐：无名） */
    KEEP(*(.xh_ccm))
    . = ALIGN(8);
    _exh_ccm = .;
  } >CCMRAM

  /* ---- 运行期池：只给边界符号，不占段（占用率按实际算） ---- */
  _sxh_ccm_pool = _exh_ccm;
  _exh_ccm_pool = ORIGIN(CCMRAM) + LENGTH(CCMRAM);
