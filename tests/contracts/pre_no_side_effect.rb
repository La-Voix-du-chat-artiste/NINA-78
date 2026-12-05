class A
  def f(x)
    require jamais: false
    puts("EFFET DE BORD")
    1
  end
end
a = A.new
a.f(1)
