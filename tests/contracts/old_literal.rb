class A
  def f
    ensure kept: old("abc") == "abc"
    ensure sized: old("abcd").length == 4
    1
  end
end
puts(A.new.f)
