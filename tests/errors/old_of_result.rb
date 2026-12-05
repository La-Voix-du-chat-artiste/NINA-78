class C
  def f(n)
    n + 1
  ensure
    old(result) == n
  end
end

puts(C.new.f(1))
