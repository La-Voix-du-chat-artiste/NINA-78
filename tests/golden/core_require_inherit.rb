# CP-74 : héritage entre classes chargées par require (parent avant enfant).
require "tests/golden/lib_parent.nina"
require "tests/golden/lib_child.nina"
c = Child.new
puts(c.hello())
