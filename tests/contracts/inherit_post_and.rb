class Parent
  def f(x)
    ensure positive: result > 0
    x
  end
end
class Child < Parent
  def f(x)
    ensure small: result < 10
    x + 1
  end
end
puts(Child.new.f(3))
Child.new.f(20)
