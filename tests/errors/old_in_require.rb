class C
  def f(n)
    require bad_old: old(n) == n
    n
  end
end

puts(C.new.f(1))
