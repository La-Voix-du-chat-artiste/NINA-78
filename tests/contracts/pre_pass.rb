class A
  def f(x)
    require pos: x > 0
    require small: x < 10
    x * 2
  end
end
puts(A.new.f(4))
