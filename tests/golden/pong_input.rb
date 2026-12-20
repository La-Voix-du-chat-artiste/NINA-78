require "lib/gfx.nina"
require "lib/pong.nina"

screen = GFX.new(2, 2)
input = PongInput.new
puts(screen.open)
puts(screen.enqueue([4, 119, true]))
e = input.poll(screen)
puts(e[0])
puts(e[1])
puts(e[2])
puts(input.validate_event([5, 1]))
puts(input.validate_event([4, 300, true]))
puts(input.validate_event(1))
e = input.validate_event([1])
puts(e[0])
puts(screen.enqueue([1]))
e = input.poll(screen)
puts(e[0])
puts(input.poll(screen) == nil)
puts(screen.close)
