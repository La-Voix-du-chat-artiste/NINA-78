class C
  def bad(n)
    n
  ensure
    result > 0
  end
end

puts(C.new.bad(0))
