require "lib/gfx.nina"

screen = GFX.new(2, 2)
screen.open
i = 0
while i < 32
  screen.enqueue([4, 119, true])
  i += 1
end
screen.enqueue([4, 113, true])
