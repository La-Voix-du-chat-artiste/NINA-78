class C
  def f(n)
    require positive: 1 / n > 0
    n
  end
end

puts(C.new.f(0))
