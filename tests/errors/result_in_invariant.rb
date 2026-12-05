class C
  invariant uses_result: result == 1

  def f
    1
  end
end
puts(C.new.f)
