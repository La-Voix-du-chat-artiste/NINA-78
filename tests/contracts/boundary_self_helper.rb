class Buffer
  invariant non_negative: @len >= 0

  def initialize
    @len = 0
  end

  def reset
    @len = 0 - 1
    self.fix
    @len
  end

  def fix
    @len = 2
    1
  end
end

puts(Buffer.new.reset)
