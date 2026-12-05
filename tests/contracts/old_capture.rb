class Counter
  def initialize
    @value = 10
  end
  def bump
    ensure incremented: result == old(@value) + 1
    @value += 1
    @value
  end
  def push_and_check
    @items_check = 0
    ensure kept: @value == old(@value)
    @value
  end
end
c = Counter.new
puts(c.bump)
puts(c.bump)
