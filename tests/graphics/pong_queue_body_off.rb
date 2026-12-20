require "lib/gfx.nina"

screen = GFX.new(2, 2)
screen.open
i = 0
while i < 32
  screen.enqueue([4, 119, true])
  i += 1
end
puts(screen.enqueue([4, 113, true]))
count = 0
while count < 32
  event = screen.poll()
  if event != nil
    count += 1
  end
end
puts(count)
puts(screen.enqueue([4, 113, true]))
puts(screen.close)
