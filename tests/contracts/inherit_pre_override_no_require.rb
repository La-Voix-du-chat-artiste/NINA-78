class Parent
  def f(x)
    require positive: x > 0
    x
  end
end
class Child < Parent
  def f(x)
    x * 2
  end
end
c = Child.new
puts(c.f(5))
c.f(-1)
