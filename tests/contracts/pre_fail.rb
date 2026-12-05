class Withdraw
  def initialize(balance)
    require pos: balance >= 0
    @balance = balance
  end
  def withdraw(amount)
    require sufficient_funds: amount <= @balance
    puts("retrait effectue")
    @balance -= amount
    @balance
  end
end
account = Withdraw.new(100)
account.withdraw(200)
