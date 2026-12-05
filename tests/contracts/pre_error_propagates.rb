class A
  def f(x)
    require weird: x > (1 / 0)
    x
  end
end
A.new.f(1)
