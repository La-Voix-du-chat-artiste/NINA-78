# Hosted GFX adapter smoke test (headless backend).
r = gfx_open(2, 2, 2, 3, "smoke")
s = r[0]
info = r[1]
puts(info.length)
b = Bytes.new(16)
puts(gfx_present(s, b, 8, 0, 0, 2, 2, 0, 0, 0, 255))
e = gfx_poll(s)
puts(e[0])
puts(e[1])
puts(gfx_now_ns(s))
puts(gfx_sleep_ns(s, 5))
puts(gfx_now_ns(s))
puts(gfx_close(s))
puts(gfx_error)
