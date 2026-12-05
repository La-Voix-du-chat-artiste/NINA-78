class Base
  def f(n)
    n
  ensure
    result >= 0
  ensure
    result >= -1
  end
end

class Child < Base
  def f(n)
    n
  ensure
    result <= 100
  end
end

c = Child.new
puts(c.f(50))
