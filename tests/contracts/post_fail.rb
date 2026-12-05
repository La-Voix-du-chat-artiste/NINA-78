class A
  def f(x)
    ensure positive_result: result > 0
    x * -1
  end
end
A.new.f(5)
