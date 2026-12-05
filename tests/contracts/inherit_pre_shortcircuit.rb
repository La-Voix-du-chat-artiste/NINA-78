class Parent
  def f(x)
    require always: true
    x
  end
end
class Child < Parent
  def f(x)
    require boom: 1 / 0 > 0
    x
  end
end
puts(Child.new.f(5))
