class B
  invariant positive: @x > 0

  def initialize
    @x = 0 - 5
  end
end

B.new
