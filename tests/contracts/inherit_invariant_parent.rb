class Parent
  invariant non_negative: @v >= 0

  def initialize
    @v = 0
  end

  def set(n)
    @v = n
  end
end

class Child < Parent
  def get
    @v
  end
end

c = Child.new
puts(c.get)
c.set(0 - 2)
