class Base
  def check(n)
    require base_small: n < 10
    n
  ensure
    result == n
  end
end

class Child < Base
  def check(n)
    require child_big: n > 100
    n
  ensure
    result == n
  end
end

c = Child.new
puts(c.check(5))
puts(c.check(500))
