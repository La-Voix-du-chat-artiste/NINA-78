# CP-10 : String#length/#size/+/== et +=
s1 = "hello"
s2 = "world"
puts(s1.length)
puts(s1.size)
puts("".length)
s3 = s1 + " " + s2
puts(s3)
puts(s3.length)
puts(s1 == "hello")
puts(s1 == s2)
puts(s1 != s2)
s1 += "!"
puts(s1)
puts(s1.length)
print("no newline: ")
print(s3)
puts("")
puts(s3 == "hello world")
