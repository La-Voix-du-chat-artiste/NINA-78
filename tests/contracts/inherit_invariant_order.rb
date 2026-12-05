class Parent
  invariant parent_holds: false

  def initialize
    @v = 0
  end
end

class Child < Parent
  invariant child_holds: false

  def go
    @v = 1
  end
end

Child.new.go
