class A
  def double(x)
    ensure twice: result == 2 * x
    x + x
  end
  def early(x)
    ensure one: result == 1
    return 1
    x
  end
end
a = A.new
puts(a.double(21))
puts(a.early(99))
