require "lib/gfx.nina"
require "lib/pong.nina"

g = PongGame.new(160, 120)
g.handle_key(32, true)
i = 0
while i < 300 && g.state != 3
  g.move_human(-3)
  g.step
  i += 1
end
puts(g.frame_count)
puts(g.state)
puts(g.left_score)
puts(g.right_score)
puts(g.ball_x)
puts(g.ball_y)
puts(g.reset_match)
puts(g.state)
puts(g.left_score)
puts(g.right_score)
puts(g.frame_count)
