class Parent
  invariant lower: @v >= 0

  def initialize
    @v = 0
  end
end

class Child < Parent
  invariant upper: @v < 10

  def bump(n)
    @v = @v + n
  end
end

c = Child.new
c.bump(4)
c.bump(4)
puts(c.bump(4))
