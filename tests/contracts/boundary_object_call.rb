class A
  def poke(b)
    b.break_it
    1
  end
end

class B
  invariant non_negative: @x >= 0

  def initialize
    @x = 0
  end

  def break_it
    @x = 0 - 1
    1
  end
end

A.new.poke(B.new)
