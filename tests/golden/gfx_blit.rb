require "lib/gfx.nina"

src = GFXSurface.new(2, 1, 4, 2, 4)
dst = GFXSurface.new(2, 1, 4, 2, 4)
src.bytes[0] = 255
src.bytes[1] = 255
src.bytes[2] = 0
src.bytes[3] = 128
puts(dst.blit(src, 0, 0, 2, 1, 0, 0))
puts(dst.bytes[0])
puts(dst.bytes[1])
puts(dst.bytes[2])
puts(dst.bytes[3])

horizontal = GFXSurface.new(3, 1, 6, 2, 6)
i = 0
while i < 6
  horizontal.bytes[i] = i + 1
  i += 1
end
puts(horizontal.blit(horizontal, 0, 0, 2, 1, 1, 0))
puts(horizontal.bytes[0])
puts(horizontal.bytes[1])
puts(horizontal.bytes[2])
puts(horizontal.bytes[3])
puts(horizontal.bytes[4])
puts(horizontal.bytes[5])

vertical = GFXSurface.new(2, 2, 4, 2, 8)
i = 0
while i < 8
  vertical.bytes[i] = i + 1
  i += 1
end
puts(vertical.blit(vertical, 0, 0, 2, 1, 0, 1))
puts(vertical.bytes[0])
puts(vertical.bytes[1])
puts(vertical.bytes[2])
puts(vertical.bytes[3])
puts(vertical.bytes[4])
puts(vertical.bytes[5])
puts(vertical.bytes[6])
puts(vertical.bytes[7])
