class C
  def square(n)
    require non_negative: n >= 0
    n * n
  end
end

puts(C.new.square(-1))
