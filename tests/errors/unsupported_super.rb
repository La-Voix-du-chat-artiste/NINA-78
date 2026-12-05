class A
  def f
    1
  end
end

class B < A
  def f
    super
  end
end

puts(B.new.f)
