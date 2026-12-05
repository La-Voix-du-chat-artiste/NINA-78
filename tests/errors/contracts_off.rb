class A
  def f(x)
    require jamais: false
    42
  end
end
puts(A.new.f(1))
