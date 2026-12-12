# examples/vector_bench.rb — référence CRuby pour vector_bench.nina
N = 1_000_000
a = Array.new(N) { |i| i % 7 }
b = Array.new(N) { |i| (i % 5) + 1 }

t0 = Process.clock_gettime(Process::CLOCK_MONOTONIC)
d = 0.0
N.times { |i| d += a[i] * b[i] }
t1 = Process.clock_gettime(Process::CLOCK_MONOTONIC)
puts("cruby while dot : #{((t1 - t0) * 1000).round} ms, dot=#{d}")
