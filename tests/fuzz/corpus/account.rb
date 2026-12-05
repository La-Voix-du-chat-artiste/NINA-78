class Account
  def initialize(balance)
    require positive: balance >= 0
    @balance = balance
  end

  def deposit(amount)
    require positive: amount > 0
    @balance += amount
  end

  def withdraw(amount)
    require sufficient_funds: amount <= @balance
    @balance -= amount
  end

  def balance
    @balance
  end
end

account = Account.new(100)
account.deposit(50)
puts(account.balance)
account.withdraw(200)
puts(account.balance)
