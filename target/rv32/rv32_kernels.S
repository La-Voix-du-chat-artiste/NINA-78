# rv32_kernels.S — hand-written RV32IMA assembly kernels for NeXS31.
#
# Hot paths ported from lib/nexs31.nina / lib/nexs31_assets.nina:
#   rv32_fill_rect        — clipped opaque RGBA8888 rectangle fill
#   rv32_fill_rect_blend  — clipped RGBA8888 rect with NXBitmap#put blend
#   rv32_fill_rgb565      — clipped opaque RGB565 rectangle fill
#   rv32_copy_rgb565      — clipped RGB565 source -> RGB565 surface copy
#                           (target present upload for format-1 sessions)
#   rv32_blit_rgba        — RGBA8888 bitmap -> RGBA8888 surface, integer
#                           scale, clip, source-over blend (sa==255 fast copy,
#                           partial alpha blends RGB and keeps dst alpha)
#   rv32_blit_rgb565      — RGBA8888 bitmap -> RGB565 surface, integer scale
#   rv32_rgba_to_rgb565   — frame pack RGBA8888 -> RGB565 for LCD/PPA output
#
# Follows the ILP32 calling convention; uses s0-s11 only with save/restore.
# Struct offsets match rv32.h:
#   Rv32Surface {pixels@0, pitch@4, width@8, height@12,
#                clip_x@16, clip_y@20, clip_w@24, clip_h@28}
#   Rv32Bitmap  {pixels@0, width@4, height@8}
# Division by 255 in the alpha path uses the M extension (divu).

    .text
    .option push
    .option norelax

# ---------------------------------------------------------------------------
# void rv32_fill_rect(const Rv32Surface *s, int32_t x, int32_t y,
#                     int32_t w, int32_t h, uint32_t rgba)
# a0=s, a1=x, a2=y, a3=w, a4=h, a5=rgba
# ---------------------------------------------------------------------------
    .globl rv32_fill_rect
    .type rv32_fill_rect, @function
rv32_fill_rect:
    beqz a0, .Lfill_ret
    blez a3, .Lfill_ret
    blez a4, .Lfill_ret
    lw t0, 24(a0)              # clip_w
    blez t0, .Lfill_ret
    lw t1, 28(a0)              # clip_h
    blez t1, .Lfill_ret

    # x1 = min(x + w, clip_x + clip_w, surface width)
    add t4, a1, a3
    lw t2, 16(a0)              # clip_x
    add t5, t2, t0
    bgt t4, t5, .Lfill_x1a
    j .Lfill_x1b
.Lfill_x1a:
    mv t4, t5
.Lfill_x1b:
    lw t5, 8(a0)               # surface width
    ble t4, t5, .Lfill_x0
    mv t4, t5
.Lfill_x0:
    # x0 = max(x, clip_x, 0)
    bge a1, t2, .Lfill_x0z
    mv a1, t2
.Lfill_x0z:
    bge a1, zero, .Lfill_xcheck
    mv a1, zero
.Lfill_xcheck:
    ble t4, a1, .Lfill_ret     # x1 <= x0

    # y1 = min(y + h, clip_y + clip_h, surface height)
    add t5, a2, a4
    lw t2, 20(a0)              # clip_y
    lw t6, 28(a0)              # clip_h
    add t3, t2, t6
    ble t5, t3, .Lfill_y1b
    mv t5, t3
.Lfill_y1b:
    lw t3, 12(a0)              # surface height
    ble t5, t3, .Lfill_y0
    mv t5, t3
.Lfill_y0:
    # y0 = max(y, clip_y, 0)
    bge a2, t2, .Lfill_y0z
    mv a2, t2
.Lfill_y0z:
    bge a2, zero, .Lfill_ysetup
    mv a2, zero
.Lfill_ysetup:
    ble t5, a2, .Lfill_ret     # y1 <= y0

    # t2 = count_x, t3 = count_y, t0 = row pointer, t1 = pitch
    sub t2, t4, a1
    sub t3, t5, a2
    lw t1, 4(a0)               # pitch
    lw t0, 0(a0)               # pixels
    mul t4, a2, t1
    add t0, t0, t4             # + y0 * pitch
    slli t4, a1, 2
    add t0, t0, t4             # + x0 * 4

.Lfill_row:
    mv t4, t0                  # column pointer
    mv t5, t2                  # column count
.Lfill_col:
    sw a5, 0(t4)
    addi t4, t4, 4
    addi t5, t5, -1
    bnez t5, .Lfill_col
    add t0, t0, t1
    addi t3, t3, -1
    bnez t3, .Lfill_row
.Lfill_ret:
    ret
    .size rv32_fill_rect, .-rv32_fill_rect

# ---------------------------------------------------------------------------
# void rv32_fill_rect_blend(const Rv32Surface *s, int32_t x, int32_t y,
#                           int32_t w, int32_t h, uint32_t rgba)
# a0=s, a1=x, a2=y, a3=w, a4=h, a5=rgba
# Clipped RGBA8888 rect using NXBitmap#put source-over composite (same
# formula as .Lpoly_put_pixel): a==0 no-op; a==255 or da==0 stores rgba;
# partial alpha computes out_a and blends RGB, writing alpha=out_a.
# ---------------------------------------------------------------------------
    .globl rv32_fill_rect_blend
    .type rv32_fill_rect_blend, @function
rv32_fill_rect_blend:
    addi sp, sp, -32
    sw s0, 0(sp)
    sw s1, 4(sp)
    sw s2, 8(sp)
    sw s3, 12(sp)
    sw s4, 16(sp)
    sw s5, 20(sp)
    sw s6, 24(sp)
    beqz a0, .Lfb_ret
    blez a3, .Lfb_ret
    blez a4, .Lfb_ret
    lw t0, 24(a0)              # clip_w
    blez t0, .Lfb_ret
    lw t1, 28(a0)              # clip_h
    blez t1, .Lfb_ret

    # x1 = min(x + w, clip_x + clip_w, surface width)
    add t4, a1, a3
    lw t2, 16(a0)              # clip_x
    add t5, t2, t0
    bgt t4, t5, .Lfb_x1a
    j .Lfb_x1b
.Lfb_x1a:
    mv t4, t5
.Lfb_x1b:
    lw t5, 8(a0)               # surface width
    ble t4, t5, .Lfb_x0
    mv t4, t5
.Lfb_x0:
    bge a1, t2, .Lfb_x0z
    mv a1, t2
.Lfb_x0z:
    bge a1, zero, .Lfb_xcheck
    mv a1, zero
.Lfb_xcheck:
    ble t4, a1, .Lfb_ret

    # y1 = min(y + h, clip_y + clip_h, surface height)
    add t5, a2, a4
    lw t2, 20(a0)              # clip_y
    lw t6, 28(a0)              # clip_h
    add t3, t2, t6
    ble t5, t3, .Lfb_y1b
    mv t5, t3
.Lfb_y1b:
    lw t3, 12(a0)              # surface height
    ble t5, t3, .Lfb_y0
    mv t5, t3
.Lfb_y0:
    bge a2, t2, .Lfb_y0z
    mv a2, t2
.Lfb_y0z:
    bge a2, zero, .Lfb_ysetup
    mv a2, zero
.Lfb_ysetup:
    ble t5, a2, .Lfb_ret

    # s1=count_x, s2=count_y, s3=row ptr, s4=pitch, s0=rgba
    sub s1, t4, a1
    sub s2, t5, a2
    lw s4, 4(a0)               # pitch
    lw s3, 0(a0)               # pixels
    mul t4, a2, s4
    add s3, s3, t4             # + y0 * pitch
    slli t4, a1, 2
    add s3, s3, t4             # + x0 * 4
    mv s0, a5

.Lfb_row:
    mv s5, s3                  # column pointer
    mv s6, s1                  # columns left
.Lfb_col:
    srli t0, s0, 24            # a
    beqz t0, .Lfb_px_done
    li t1, 255
    beq t0, t1, .Lfb_store_word
    lbu t2, 3(s5)              # da
    beqz t2, .Lfb_store_word
    sub t3, t1, t0             # inv = 255 - a
    mul t5, t0, t1             # a * 255
    mul t6, t2, t3             # da * inv
    add t5, t5, t6
    divu t5, t5, t1            # out_a
    beqz t5, .Lfb_px_done
    mul t6, t5, t1             # denom = out_a * 255
    mul a6, t2, t3             # da * inv
    andi a7, s0, 255
    mul a7, a7, t0
    mul a7, a7, t1
    lbu t3, 0(s5)
    mul t3, t3, a6
    add a7, a7, t3
    divu a7, a7, t6
    sb a7, 0(s5)
    srli a7, s0, 8
    andi a7, a7, 255
    mul a7, a7, t0
    mul a7, a7, t1
    lbu t3, 1(s5)
    mul t3, t3, a6
    add a7, a7, t3
    divu a7, a7, t6
    sb a7, 1(s5)
    srli a7, s0, 16
    andi a7, a7, 255
    mul a7, a7, t0
    mul a7, a7, t1
    lbu t3, 2(s5)
    mul t3, t3, a6
    add a7, a7, t3
    divu a7, a7, t6
    sb a7, 2(s5)
    sb t5, 3(s5)
    j .Lfb_px_done
.Lfb_store_word:
    sw s0, 0(s5)
.Lfb_px_done:
    addi s5, s5, 4
    addi s6, s6, -1
    bnez s6, .Lfb_col
    add s3, s3, s4
    addi s2, s2, -1
    bnez s2, .Lfb_row
.Lfb_ret:
    lw s0, 0(sp)
    lw s1, 4(sp)
    lw s2, 8(sp)
    lw s3, 12(sp)
    lw s4, 16(sp)
    lw s5, 20(sp)
    lw s6, 24(sp)
    addi sp, sp, 32
    ret
    .size rv32_fill_rect_blend, .-rv32_fill_rect_blend

# ---------------------------------------------------------------------------
# void rv32_fill_rgb565(const Rv32Surface *s, int32_t x, int32_t y,
#                       int32_t w, int32_t h, uint32_t rgb565)
# a0=s, a1=x, a2=y, a3=w, a4=h, a5=rgb565 (low 16 bits stored little-endian)
# ---------------------------------------------------------------------------
    .globl rv32_fill_rgb565
    .type rv32_fill_rgb565, @function
rv32_fill_rgb565:
    beqz a0, .Lfill565_ret
    blez a3, .Lfill565_ret
    blez a4, .Lfill565_ret
    lw t0, 24(a0)              # clip_w
    blez t0, .Lfill565_ret
    lw t1, 28(a0)              # clip_h
    blez t1, .Lfill565_ret

    add t4, a1, a3             # x1 = x + w
    lw t2, 16(a0)              # clip_x
    add t5, t2, t0             # clip_x + clip_w
    bgt t4, t5, .Lfill565_x1a
    j .Lfill565_x1b
.Lfill565_x1a:
    mv t4, t5
.Lfill565_x1b:
    lw t5, 8(a0)               # surface width
    ble t4, t5, .Lfill565_x0
    mv t4, t5
.Lfill565_x0:
    bge a1, t2, .Lfill565_x0z
    mv a1, t2
.Lfill565_x0z:
    bge a1, zero, .Lfill565_xcheck
    mv a1, zero
.Lfill565_xcheck:
    ble t4, a1, .Lfill565_ret

    add t5, a2, a4             # y1 = y + h
    lw t2, 20(a0)              # clip_y
    lw t6, 28(a0)              # clip_h
    add t3, t2, t6
    ble t5, t3, .Lfill565_y1b
    mv t5, t3
.Lfill565_y1b:
    lw t3, 12(a0)              # surface height
    ble t5, t3, .Lfill565_y0
    mv t5, t3
.Lfill565_y0:
    bge a2, t2, .Lfill565_y0z
    mv a2, t2
.Lfill565_y0z:
    bge a2, zero, .Lfill565_ysetup
    mv a2, zero
.Lfill565_ysetup:
    ble t5, a2, .Lfill565_ret

    sub t2, t4, a1             # count_x
    sub t3, t5, a2             # count_y
    lw t1, 4(a0)               # pitch
    lw t0, 0(a0)               # pixels
    mul t4, a2, t1
    add t0, t0, t4             # + y0 * pitch
    slli t4, a1, 1
    add t0, t0, t4             # + x0 * 2

.Lfill565_row:
    mv t4, t0                  # column pointer
    mv t5, t2                  # column count
.Lfill565_col:
    sh a5, 0(t4)
    addi t4, t4, 2
    addi t5, t5, -1
    bnez t5, .Lfill565_col
    add t0, t0, t1
    addi t3, t3, -1
    bnez t3, .Lfill565_row
.Lfill565_ret:
    ret
    .size rv32_fill_rgb565, .-rv32_fill_rgb565

# ---------------------------------------------------------------------------
# void rv32_copy_rgb565(const Rv32Surface *s, const uint8_t *src,
#                       int32_t src_pitch, int32_t x, int32_t y,
#                       int32_t w, int32_t h)
# a0=s, a1=src, a2=src_pitch, a3=x, a4=y, a5=w, a6=h
# ---------------------------------------------------------------------------
    .globl rv32_copy_rgb565
    .type rv32_copy_rgb565, @function
rv32_copy_rgb565:
    addi sp, sp, -32
    sw s0, 0(sp)
    sw s1, 4(sp)
    sw s2, 8(sp)
    sw s3, 12(sp)
    sw s4, 16(sp)
    sw s5, 20(sp)
    sw s6, 24(sp)
    sw s7, 28(sp)
    beqz a0, .Lcopy565_done
    beqz a1, .Lcopy565_done
    blez a5, .Lcopy565_done
    blez a6, .Lcopy565_done
    lw t0, 24(a0)              # clip_w
    blez t0, .Lcopy565_done
    lw t1, 28(a0)              # clip_h
    blez t1, .Lcopy565_done
    mv s5, a3                  # original x
    mv s6, a4                  # original y

    add t4, a3, a5             # x1 = x + w
    lw t2, 16(a0)              # clip_x
    add t5, t2, t0             # clip_x + clip_w
    bgt t4, t5, .Lcopy565_x1a
    j .Lcopy565_x1b
.Lcopy565_x1a:
    mv t4, t5
.Lcopy565_x1b:
    lw t5, 8(a0)               # surface width
    ble t4, t5, .Lcopy565_x0
    mv t4, t5
.Lcopy565_x0:
    bge a3, t2, .Lcopy565_x0z
    mv a3, t2
.Lcopy565_x0z:
    bge a3, zero, .Lcopy565_xcheck
    mv a3, zero
.Lcopy565_xcheck:
    ble t4, a3, .Lcopy565_done

    add t5, a4, a6             # y1 = y + h
    lw t2, 20(a0)              # clip_y
    lw t6, 28(a0)              # clip_h
    add t3, t2, t6
    ble t5, t3, .Lcopy565_y1b
    mv t5, t3
.Lcopy565_y1b:
    lw t3, 12(a0)              # surface height
    ble t5, t3, .Lcopy565_y0
    mv t5, t3
.Lcopy565_y0:
    bge a4, t2, .Lcopy565_y0z
    mv a4, t2
.Lcopy565_y0z:
    bge a4, zero, .Lcopy565_ysetup
    mv a4, zero
.Lcopy565_ysetup:
    ble t5, a4, .Lcopy565_done

    sub s0, t4, a3             # count_x
    sub s1, t5, a4             # count_y
    lw s4, 4(a0)               # dst pitch
    lw t0, 0(a0)               # dst pixels
    mul t1, a4, s4
    add t0, t0, t1             # dst + y0 * pitch
    slli t1, a3, 1
    add s3, t0, t1             # + x0 * 2
    # src row = src + (y0 - y) * src_pitch + (x0 - x) * 2
    sub t1, a4, s6
    mul t1, t1, a2
    add s2, a1, t1
    sub t2, a3, s5
    slli t2, t2, 1
    add s2, s2, t2
.Lcopy565_row:
    mv t0, s2                  # source column pointer
    mv t4, s3                  # destination column pointer
    mv t5, s0                  # column count
.Lcopy565_col:
    lhu t6, 0(t0)
    sh t6, 0(t4)
    addi t0, t0, 2
    addi t4, t4, 2
    addi t5, t5, -1
    bnez t5, .Lcopy565_col
    add s2, s2, a2
    add s3, s3, s4
    addi s1, s1, -1
    bnez s1, .Lcopy565_row
.Lcopy565_done:
    lw s0, 0(sp)
    lw s1, 4(sp)
    lw s2, 8(sp)
    lw s3, 12(sp)
    lw s4, 16(sp)
    lw s5, 20(sp)
    lw s6, 24(sp)
    lw s7, 28(sp)
    addi sp, sp, 32
    ret
    .size rv32_copy_rgb565, .-rv32_copy_rgb565

# ---------------------------------------------------------------------------
# void rv32_blit_rgba(const Rv32Surface *s, const Rv32Bitmap *bmp,
#                     int32_t x, int32_t y, int32_t scale)
# a0=s, a1=bmp, a2=x, a3=y, a4=scale
# ---------------------------------------------------------------------------
    .globl rv32_blit_rgba
    .type rv32_blit_rgba, @function
rv32_blit_rgba:
    addi sp, sp, -48
    sw s0, 0(sp)
    sw s1, 4(sp)
    sw s2, 8(sp)
    sw s3, 12(sp)
    sw s4, 16(sp)
    sw s5, 20(sp)
    sw s6, 24(sp)
    sw s7, 28(sp)
    sw s8, 32(sp)
    sw s9, 36(sp)
    sw s10, 40(sp)
    sw s11, 44(sp)
    mv s0, a0                  # surface
    mv s1, a1                  # bitmap
    mv s2, a2                  # x
    mv s3, a3                  # y
    mv s4, a4                  # scale
    beqz s0, .Lbr_done
    beqz s1, .Lbr_done
    blez s4, .Lbr_done
    lw t0, 24(s0)              # clip_w
    blez t0, .Lbr_done
    lw t0, 28(s0)              # clip_h
    blez t0, .Lbr_done
    lw s7, 0(s1)               # src pixels
    beqz s7, .Lbr_done
    lw s5, 4(s1)               # src width
    lw s6, 8(s1)               # src height
    blez s5, .Lbr_done
    blez s6, .Lbr_done
    mul s8, s5, s4             # out_w = src_w * scale
    mul s9, s6, s4             # out_h = src_h * scale
    li s10, 0                  # dy
.Lbr_dy:
    bge s10, s9, .Lbr_done
    add t0, s3, s10            # qy = y + dy
    lw t1, 20(s0)              # clip_y
    blt t0, t1, .Lbr_next_dy
    lw t2, 28(s0)              # clip_h
    add t2, t1, t2
    bge t0, t2, .Lbr_next_dy
    bltz t0, .Lbr_next_dy
    lw t2, 12(s0)              # surface height
    bge t0, t2, .Lbr_next_dy
    # a0 = destination row pointer
    lw t1, 0(s0)               # pixels
    lw t2, 4(s0)               # pitch
    mul t3, t0, t2
    add a0, t1, t3
    li s11, 0                  # dx
.Lbr_dx:
    bge s11, s8, .Lbr_next_dy
    add t0, s2, s11            # qx = x + dx
    lw t1, 16(s0)              # clip_x
    blt t0, t1, .Lbr_next_dx
    lw t2, 24(s0)              # clip_w
    add t2, t1, t2
    bge t0, t2, .Lbr_next_dx
    bltz t0, .Lbr_next_dx
    lw t2, 8(s0)               # surface width
    bge t0, t2, .Lbr_next_dx
    # source pixel pointer t1 = src + ((dy/scale)*sw + dx/scale)*4
    divu t1, s10, s4
    divu t2, s11, s4
    mul t1, t1, s5
    add t1, t1, t2
    slli t1, t1, 2
    add t1, s7, t1
    lbu t2, 3(t1)              # sa
    beqz t2, .Lbr_next_dx
    slli t3, t0, 2
    add a1, a0, t3             # destination pixel pointer
    li t3, 255
    beq t2, t3, .Lbr_copy
    # partial alpha: RGB = (src*sa + dst*(255-sa)) / 255, dst alpha kept
    sub t4, t3, t2             # inv = 255 - sa
    lbu t5, 0(t1)
    lbu t6, 0(a1)
    mul t5, t5, t2
    mul t6, t6, t4
    add t5, t5, t6
    divu t5, t5, t3
    sb t5, 0(a1)
    lbu t5, 1(t1)
    lbu t6, 1(a1)
    mul t5, t5, t2
    mul t6, t6, t4
    add t5, t5, t6
    divu t5, t5, t3
    sb t5, 1(a1)
    lbu t5, 2(t1)
    lbu t6, 2(a1)
    mul t5, t5, t2
    mul t6, t6, t4
    add t5, t5, t6
    divu t5, t5, t3
    sb t5, 2(a1)
    j .Lbr_next_dx
.Lbr_copy:
    lw t5, 0(t1)               # source alpha is 255: copy whole word
    sw t5, 0(a1)
.Lbr_next_dx:
    addi s11, s11, 1
    j .Lbr_dx
.Lbr_next_dy:
    addi s10, s10, 1
    j .Lbr_dy
.Lbr_done:
    lw s0, 0(sp)
    lw s1, 4(sp)
    lw s2, 8(sp)
    lw s3, 12(sp)
    lw s4, 16(sp)
    lw s5, 20(sp)
    lw s6, 24(sp)
    lw s7, 28(sp)
    lw s8, 32(sp)
    lw s9, 36(sp)
    lw s10, 40(sp)
    lw s11, 44(sp)
    addi sp, sp, 48
    ret
    .size rv32_blit_rgba, .-rv32_blit_rgba

# ---------------------------------------------------------------------------
# void rv32_blit_rgb565(const Rv32Surface *s, const Rv32Bitmap *bmp,
#                       int32_t x, int32_t y, int32_t scale)
# ---------------------------------------------------------------------------
    .globl rv32_blit_rgb565
    .type rv32_blit_rgb565, @function
rv32_blit_rgb565:
    addi sp, sp, -48
    sw s0, 0(sp)
    sw s1, 4(sp)
    sw s2, 8(sp)
    sw s3, 12(sp)
    sw s4, 16(sp)
    sw s5, 20(sp)
    sw s6, 24(sp)
    sw s7, 28(sp)
    sw s8, 32(sp)
    sw s9, 36(sp)
    sw s10, 40(sp)
    sw s11, 44(sp)
    mv s0, a0
    mv s1, a1
    mv s2, a2
    mv s3, a3
    mv s4, a4
    beqz s0, .Lb5_done
    beqz s1, .Lb5_done
    blez s4, .Lb5_done
    lw t0, 24(s0)
    blez t0, .Lb5_done
    lw t0, 28(s0)
    blez t0, .Lb5_done
    lw s7, 0(s1)
    beqz s7, .Lb5_done
    lw s5, 4(s1)
    lw s6, 8(s1)
    blez s5, .Lb5_done
    blez s6, .Lb5_done
    mul s8, s5, s4
    mul s9, s6, s4
    li s10, 0
.Lb5_dy:
    bge s10, s9, .Lb5_done
    add t0, s3, s10
    lw t1, 20(s0)
    blt t0, t1, .Lb5_next_dy
    lw t2, 28(s0)
    add t2, t1, t2
    bge t0, t2, .Lb5_next_dy
    bltz t0, .Lb5_next_dy
    lw t2, 12(s0)
    bge t0, t2, .Lb5_next_dy
    lw t1, 0(s0)
    lw t2, 4(s0)
    mul t3, t0, t2
    add a0, t1, t3             # destination row pointer
    li s11, 0
.Lb5_dx:
    bge s11, s8, .Lb5_next_dy
    add t0, s2, s11
    lw t1, 16(s0)
    blt t0, t1, .Lb5_next_dx
    lw t2, 24(s0)
    add t2, t1, t2
    bge t0, t2, .Lb5_next_dx
    bltz t0, .Lb5_next_dx
    lw t2, 8(s0)
    bge t0, t2, .Lb5_next_dx
    divu t1, s10, s4
    divu t2, s11, s4
    mul t1, t1, s5
    add t1, t1, t2
    slli t1, t1, 2
    add t1, s7, t1
    lbu t2, 3(t1)
    beqz t2, .Lb5_next_dx
    slli t3, t0, 1
    add a1, a0, t3             # destination RGB565 pixel pointer
    lbu t5, 0(t1)
    srli t5, t5, 3
    slli t5, t5, 11
    lbu t6, 1(t1)
    srli t6, t6, 2
    slli t6, t6, 5
    or t5, t5, t6
    lbu t6, 2(t1)
    srli t6, t6, 3
    or t5, t5, t6
    sh t5, 0(a1)
.Lb5_next_dx:
    addi s11, s11, 1
    j .Lb5_dx
.Lb5_next_dy:
    addi s10, s10, 1
    j .Lb5_dy
.Lb5_done:
    lw s0, 0(sp)
    lw s1, 4(sp)
    lw s2, 8(sp)
    lw s3, 12(sp)
    lw s4, 16(sp)
    lw s5, 20(sp)
    lw s6, 24(sp)
    lw s7, 28(sp)
    lw s8, 32(sp)
    lw s9, 36(sp)
    lw s10, 40(sp)
    lw s11, 44(sp)
    addi sp, sp, 48
    ret
    .size rv32_blit_rgb565, .-rv32_blit_rgb565

# ---------------------------------------------------------------------------
# void rv32_rgba_to_rgb565(const uint8_t *src, int32_t src_pitch,
#                          uint16_t *dst, int32_t dst_pitch_bytes,
#                          int32_t w, int32_t h)
# a0=src, a1=src_pitch, a2=dst, a3=dst_pitch_bytes, a4=w, a5=h
# ---------------------------------------------------------------------------
    .globl rv32_rgba_to_rgb565
    .type rv32_rgba_to_rgb565, @function
rv32_rgba_to_rgb565:
    blez a4, .Lpack_ret
    blez a5, .Lpack_ret
    beqz a0, .Lpack_ret
    beqz a2, .Lpack_ret
    mv t2, a0                  # src row
    mv t3, a2                  # dst row
    li t0, 0                   # row
.Lpack_row:
    bge t0, a5, .Lpack_ret
    mv t4, t2                  # src ptr
    mv t5, t3                  # dst ptr
    li t1, 0                   # col
.Lpack_col:
    bge t1, a4, .Lpack_row_end
    lbu t6, 0(t4)
    srli t6, t6, 3
    slli t6, t6, 11
    lbu a0, 1(t4)
    srli a0, a0, 2
    slli a0, a0, 5
    or t6, t6, a0
    lbu a0, 2(t4)
    srli a0, a0, 3
    or t6, t6, a0
    sh t6, 0(t5)
    addi t4, t4, 4
    addi t5, t5, 2
    addi t1, t1, 1
    j .Lpack_col
.Lpack_row_end:
    add t2, t2, a1
    add t3, t3, a3
    addi t0, t0, 1
    j .Lpack_row
.Lpack_ret:
    ret
    .size rv32_rgba_to_rgb565, .-rv32_rgba_to_rgb565

# ---------------------------------------------------------------------------
# void rv32_raster_poly(const Rv32PolyArgs *a)
# a0 = args: pixels@0, pitch@4, width@8, height@12, xs@16, ys@20,
#            count@24, rgba@28, scratch@32, scratch_cap@36
#
# Even-odd scanline polygon fill matching NXAsset#raster_poly:
# pixel-centre sampling (yc2 = 2y+1), edge intersections in 1/1024-pixel
# fixed point with Ruby floor division, insertion sort, pairs filled with
# NXBitmap#put source-over composite (opaque fast path).
# Coordinate range assumption: 32-bit intermediate products fit
# (|x|, |y| <= 256, adequate for 320x240 assets); scratch_cap bounds the
# per-scanline intersection list.
# ---------------------------------------------------------------------------
    .globl rv32_raster_poly
    .type rv32_raster_poly, @function
rv32_raster_poly:
    addi sp, sp, -64
    sw ra, 60(sp)
    sw s0, 0(sp)
    sw s1, 4(sp)
    sw s2, 8(sp)
    sw s3, 12(sp)
    sw s4, 16(sp)
    sw s5, 20(sp)
    sw s6, 24(sp)
    sw s7, 28(sp)
    sw s8, 32(sp)
    sw s9, 36(sp)
    sw s10, 40(sp)
    sw s11, 44(sp)
    beqz a0, .Lpoly_done
    mv s0, a0
    lw t0, 0(s0)               # pixels
    beqz t0, .Lpoly_done
    lw t0, 16(s0)              # xs
    beqz t0, .Lpoly_done
    lw t0, 20(s0)              # ys
    beqz t0, .Lpoly_done
    lw t0, 32(s0)              # scratch
    beqz t0, .Lpoly_done
    lw t0, 24(s0)              # count
    li t1, 3
    blt t0, t1, .Lpoly_done
    lw t0, 8(s0)               # width
    blez t0, .Lpoly_done
    lw t0, 12(s0)              # height
    blez t0, .Lpoly_done
    lw t0, 36(s0)              # scratch_cap
    blez t0, .Lpoly_done

    lw s5, 16(s0)              # xs
    lw s6, 20(s0)              # ys
    lw s7, 24(s0)              # count
    lw s3, 32(s0)              # scratch
    lw s4, 36(s0)              # scratch_cap
    lw s11, 28(s0)             # rgba
    li s1, 0                   # y
.Lpoly_y_loop:
    lw t0, 12(s0)              # height
    bge s1, t0, .Lpoly_done
    slli s8, s1, 1
    addi s8, s8, 1             # yc2 = 2y + 1
    li s2, 0                   # n_inter
    li s9, 0                   # i
.Lpoly_edge_loop:
    bge s9, s7, .Lpoly_edges_done
    addi t0, s9, 1             # j = i + 1
    bne t0, s7, .Lpoly_j_ok
    li t0, 0
.Lpoly_j_ok:
    slli t1, s9, 2
    add t1, s5, t1
    lw t1, 0(t1)               # x1
    slli t2, s9, 2
    add t2, s6, t2
    lw t2, 0(t2)               # y1
    slli t3, t0, 2
    add t3, s5, t3
    lw t3, 0(t3)               # x2
    slli t4, t0, 2
    add t4, s6, t4
    lw t4, 0(t4)               # y2
    slli t5, t2, 1             # y1c
    slli t6, t4, 1             # y2c
    li a0, 0
    bgt t5, s8, .Lpoly_check2
    bge s8, t6, .Lpoly_check2
    li a0, 1
    j .Lpoly_cross_done
.Lpoly_check2:
    bgt t6, s8, .Lpoly_cross_done
    bge s8, t5, .Lpoly_cross_done
    li a0, 1
.Lpoly_cross_done:
    beqz a0, .Lpoly_edge_next
    # num = (x2 - x1) * (yc2 - y1c); xfp = x1*1024 + (num*1024)/den
    sub a1, t3, t1
    sub a2, s8, t5
    mul a3, a1, a2
    slli a3, a3, 10
    sub a4, t6, t5             # den
    div a5, a3, a4             # C truncation toward zero
    rem a6, a3, a4
    beqz a6, .Lpoly_q_done
    slt a7, a6, zero           # r < 0
    slt a2, a4, zero           # den < 0
    beq a7, a2, .Lpoly_q_done
    addi a5, a5, -1            # Ruby floor adjustment
.Lpoly_q_done:
    slli t5, t1, 10
    add t5, t5, a5
    bge s2, s4, .Lpoly_edge_next
    slli t6, s2, 2
    add t6, s3, t6
    sw t5, 0(t6)
    addi s2, s2, 1
.Lpoly_edge_next:
    addi s9, s9, 1
    j .Lpoly_edge_loop
.Lpoly_edges_done:
    # insertion sort scratch[0..n_inter-1]
    li t0, 1
.Lpoly_sort_outer:
    bge t0, s2, .Lpoly_sort_done
    slli t1, t0, 2
    add t1, s3, t1
    lw t2, 0(t1)               # key
    addi t3, t0, -1            # j
.Lpoly_sort_inner:
    bltz t3, .Lpoly_sort_place
    slli t4, t3, 2
    add t4, s3, t4
    lw t5, 0(t4)               # scratch[j]
    ble t5, t2, .Lpoly_sort_place
    sw t5, 4(t4)               # scratch[j+1] = scratch[j]
    addi t3, t3, -1
    j .Lpoly_sort_inner
.Lpoly_sort_place:
    slli t4, t3, 2
    add t4, s3, t4
    sw t2, 4(t4)
    addi t0, t0, 1
    j .Lpoly_sort_outer
.Lpoly_sort_done:
    li s9, 0                   # k
.Lpoly_pair_loop:
    addi t0, s9, 1
    bge t0, s2, .Lpoly_row_done
    slli t1, s9, 2
    add t1, s3, t1
    lw t2, 0(t1)               # left
    lw t3, 4(t1)               # right
    addi a0, t2, -512
    jal ra, .Lpoly_ceil1024
    mv a1, a0                  # start_x
    addi a0, t3, -512
    jal ra, .Lpoly_ceil1024
    mv a2, a0                  # end_x
    bge a1, zero, .Lpoly_clip_end
    li a1, 0
.Lpoly_clip_end:
    lw a3, 8(s0)               # width
    ble a2, a3, .Lpoly_clip_done
    mv a2, a3
.Lpoly_clip_done:
    bge a1, a2, .Lpoly_pair_next
    lw t4, 0(s0)               # pixels
    lw t5, 4(s0)               # pitch
    mul t6, s1, t5
    add a4, t4, t6             # row pointer
    mv t4, a1                  # px = start_x
.Lpoly_fill_px:
    bge t4, a2, .Lpoly_pair_next
    slli t5, t4, 2
    add a5, a4, t5             # dst pixel pointer
    jal ra, .Lpoly_put_pixel   # uses a5, s11; preserves t4/a1/a2/a4
    addi t4, t4, 1
    j .Lpoly_fill_px
.Lpoly_pair_next:
    addi s9, s9, 2
    j .Lpoly_pair_loop
.Lpoly_row_done:
    addi s1, s1, 1
    j .Lpoly_y_loop
.Lpoly_done:
    lw ra, 60(sp)
    lw s0, 0(sp)
    lw s1, 4(sp)
    lw s2, 8(sp)
    lw s3, 12(sp)
    lw s4, 16(sp)
    lw s5, 20(sp)
    lw s6, 24(sp)
    lw s7, 28(sp)
    lw s8, 32(sp)
    lw s9, 36(sp)
    lw s10, 40(sp)
    lw s11, 44(sp)
    addi sp, sp, 64
    ret
    .size rv32_raster_poly, .-rv32_raster_poly

# Internal helper: ceil_div1024(a0) -> a0; clobbers t5, t6.
.Lpoly_ceil1024:
    bge a0, zero, .Lceil_pos
    sub t5, zero, a0
    addi t5, t5, 1023
    srli t5, t5, 10
    sub a0, zero, t5
    ret
.Lceil_pos:
    addi t5, a0, 1023
    srli t5, t5, 10
    mv a0, t5
    ret

# Internal helper: NXBitmap#put at pixel pointer a5 with rgba in s11.
# Clobbers t0,t1,t2,t3,t5,t6,a6,a7; preserves t4, a1,a2,a4 and s regs.
.Lpoly_put_pixel:
    srli t0, s11, 24           # a
    beqz t0, .Lpp_ret
    li t1, 255
    beq t0, t1, .Lpp_opaque
    lbu t2, 3(a5)              # da
    beqz t2, .Lpp_empty
    sub t3, t1, t0             # inv = 255 - a
    mul t5, t0, t1             # a * 255
    mul t6, t2, t3             # da * inv
    add t5, t5, t6
    divu t5, t5, t1            # out_a
    beqz t5, .Lpp_ret
    mul t6, t5, t1             # denom = out_a * 255
    mul a6, t2, t3             # da * inv
    andi a7, s11, 255
    mul a7, a7, t0
    mul a7, a7, t1
    lbu t3, 0(a5)
    mul t3, t3, a6
    add a7, a7, t3
    divu a7, a7, t6
    sb a7, 0(a5)
    srli a7, s11, 8
    andi a7, a7, 255
    mul a7, a7, t0
    mul a7, a7, t1
    lbu t3, 1(a5)
    mul t3, t3, a6
    add a7, a7, t3
    divu a7, a7, t6
    sb a7, 1(a5)
    srli a7, s11, 16
    andi a7, a7, 255
    mul a7, a7, t0
    mul a7, a7, t1
    lbu t3, 2(a5)
    mul t3, t3, a6
    add a7, a7, t3
    divu a7, a7, t6
    sb a7, 2(a5)
    sb t5, 3(a5)
    ret
.Lpp_opaque:
.Lpp_empty:
    sw s11, 0(a5)
.Lpp_ret:
    ret

    .option pop
    .section .note.GNU-stack,"",@progbits
