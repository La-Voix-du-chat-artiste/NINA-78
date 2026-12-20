require "lib/gfx.nina"

q = GFXEventQueue.new(8)
puts(q.valid_event(1))
puts(q.valid_event("x"))
puts(q.valid_event([5, 1]))
puts(q.valid_event([4, "x", true]))
puts(q.valid_event([3, 1, "x"]))
puts(q.valid_event([6, 0, 0, "x"]))
puts(q.valid_event([7, 0, 0, 0, "x"]))
puts(q.valid_event([5, "ok"]))
puts(q.valid_event([4, 65, true]))
puts(q.valid_event([6, -1, 2, 3]))
puts(q.valid_event([7, -1, 2, 3, false]))
