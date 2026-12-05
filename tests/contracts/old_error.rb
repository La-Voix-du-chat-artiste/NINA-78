class A
  def f
    ensure bad: result == old(1 / 0)
    1
  end
end
A.new.f
