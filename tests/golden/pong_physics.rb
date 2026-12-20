require "lib/gfx.nina"
require "lib/pong.nina"

w = PongGame.new(160, 32)
w.handle_key(32, true)
i = 0
while i < 15
  w.step
  i += 1
end
puts(w.ball_y)
puts(w.ball_vy)
puts(w.frame_count)

p = PongGame.new(160, 32)
p.handle_key(32, true)
i = 0
while i < 100 && p.ball_vx > 0
  p.step
  i += 1
end
puts(p.frame_count)
puts(p.ball_vx)
puts(p.left_score)
puts(p.right_score)

m = PongGame.new(160, 120)
m.handle_key(32, true)
i = 0
while i < 20
  m.move_human(-3)
  i += 1
end
puts(m.left_y)
i = 0
while i < 40
  m.move_human(3)
  i += 1
end
puts(m.left_y)
