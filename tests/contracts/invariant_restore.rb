class B
  invariant non_negative: @x >= 0

  def initialize
    @x = 0
  end

  def go
    @x = 0 - 1
    fix
    @x
  end

  def fix
    @x = 5
    1
  end
end

puts(B.new.go)
