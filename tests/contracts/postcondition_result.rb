class C
  def inc(n)
    require finite: n > 0
    n + 1
  ensure
    result == n + 1
  end
end

puts(C.new.inc(41))
