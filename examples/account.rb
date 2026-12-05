# Exemple de référence Spinelite — Account
# Doit respecter exactement docs/grammar.md et docs/contracts.md.
#
# Sortie attendue :
#   150
#   40
#   puis échec : SP_ERR_PRECONDITION, require 'sufficient_funds' failed
#   dans Account#withdraw, avec solde inchangé (40).

class Account
  invariant balance_not_negative: @balance >= 0

  def initialize(initial)
    require positive_initial: initial >= 0
    @balance = initial
  end

  def deposit(amount)
    require positive_amount: amount > 0
    @balance = @balance + amount
  ensure
    result == old(@balance) + amount
  end

  def withdraw(amount)
    require sufficient_funds: amount > 0 && amount <= @balance
    @balance = @balance - amount
  ensure
    result == old(@balance) - amount
  end

  def balance
    @balance
  end
end

account = Account.new(100)
account.deposit(50)
puts(account.balance)
account.withdraw(110)
puts(account.balance)
account.withdraw(200)
puts(account.balance)
