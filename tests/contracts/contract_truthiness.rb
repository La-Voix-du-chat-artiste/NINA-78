class C
  def f(flag)
    require truthy: flag
    flag
  end
end

puts(C.new.f(0))
