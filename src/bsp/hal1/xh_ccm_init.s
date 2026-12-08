/**
 * @file    xh_ccm_init.s
 * @brief   X-HiBer-CCM 的启动级 ASM 助手：CCM 指令段搬运（无 libc 依赖，
 *          可在 C 运行时初始化之前调用）。
 *
 * XH_CCM_BSP_CopyCodeSection(dst, src, len)：
 *   r0 = 目的（CCM 内 VMA），r1 = 源（Flash 中 LMA），r2 = 字节数。
 *   按 4 字节搬运、尾部逐字节补齐；调用方负责 dsb/isb 屏障。
 *
 * 该符号由 BSP 以弱默认实现兜底（host 测试或未编入本文件时走 C 版本）。
 */
  .syntax unified
  .cpu cortex-m4
  .thumb

  .section .text.XH_CCM_BSP_CopyCodeSection, "ax"
  .global XH_CCM_BSP_CopyCodeSection
  .thumb_func
  .type XH_CCM_BSP_CopyCodeSection, %function
XH_CCM_BSP_CopyCodeSection:
  /* r4-r6 被调用者保存；naked 之外的普通函数允许使用 */
  push {r4-r6, lr}
  movs r3, #0                /* 已搬运字节数 */
1:
  subs r4, r2, r3            /* 剩余字节 */
  cmp  r4, #4
  blo  2f
  ldr  r5, [r1, r3]
  str  r5, [r0, r3]
  adds r3, #4
  b    1b
2:
  cmp  r3, r2
  bhs  3f
  ldrb r5, [r1, r3]
  strb r5, [r0, r3]
  adds r3, #1
  b    2b
3:
  pop  {r4-r6, pc}

  .size XH_CCM_BSP_CopyCodeSection, . - XH_CCM_BSP_CopyCodeSection
