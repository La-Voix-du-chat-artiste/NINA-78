class Box
  def f(x)
    require present: x != nil
    true
  end
end
b = Box.new
puts(b.f([1]))
puts(b.f([2]))
