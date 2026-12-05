class Buffer
  invariant non_negative: @len >= 0

  def initialize
    @len = 0
  end

  def push
    @len += 1
    @len
  end

  def pop
    @len -= 1
    @len
  end
end

b = Buffer.new
b.push
b.push
b.pop
puts(b.pop)
b.pop
