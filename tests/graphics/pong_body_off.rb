require "lib/gfx.nina"
require "lib/pong.nina"

g = PongGame.new(160, 120)
puts(g.move_human(-3))
puts(g.left_y)
puts(g.handle_key(300, true))
puts(g.quit_requested)
puts(g.handle_event(1))
puts(g.state)

screen = GFX.new(32, 32)
rg = PongGame.new(32, 32)
renderer = PongRenderer.new(screen)
small = GFXSurface.new(1, 1, 4, 4, 4)
puts(screen.open)
puts(rg.render(small))
puts(small.bytes[0])
puts(renderer.render(rg))
puts(renderer.present(rg))
puts(screen.close)
