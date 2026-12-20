require "lib/gfx.nina"
q = GFXEventQueue.new(1)
puts(q.push([1]))
puts(q.push([2]))
puts(q.count)
s = GFXSurface.new(1, 1, 4, 4, 4)
puts(s.set_pixel(1, 0, 0, 0, 0, 255))
puts(s.get_pixel(0, 0)[0])
