class Buffer
  invariant size_ok: @len >= 0

  def initialize
    @len = 0
  end

  def reset
    @len = 0 - 1
    fix
  end

  def fix
    @len = 0
    1
  end

  def len
    @len
  end
end

b = Buffer.new
b.reset
puts(b.len)
