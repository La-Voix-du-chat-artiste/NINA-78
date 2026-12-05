class Parent
  def f(x)
    require big: x > 100
    x
  end
end
class Child < Parent
  def f(x)
    require small: x < 0
    x
  end
end
c = Child.new
puts(c.f(-5))
puts(c.f(200))
