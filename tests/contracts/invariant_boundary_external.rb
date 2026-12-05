class Buffer
  invariant size_ok: @len >= 0

  def initialize
    @len = 0
  end

  def set(n)
    @len = n
    1
  end
end

b = Buffer.new
b.set(0 - 1)
