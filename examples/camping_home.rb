# camping_home.rb — page de lancement façon rubycamping.org, servie par
# REGAL (CP-58). « Camping goes camping on 25/12 at 0:00. »
# Lancer via tests/run_camping_home.sh (concatène examples/regal.rb).

class CampingHome < RegalApp
  def call(env)
    if env.path == "/"
      return [200, [["Content-Type", "text/html"]], [self.view_home]]
    end
    return [404, [["Content-Type", "text/html"]], [self.view_404(env)]]
  end

  def view_home
    page = "<html><head><title>Camping</title></head><body>"
    page = page + "<h1>Camping</h1>"
    page = page + "<p>A microframework. Four kilobytes. NINA-78 edition, served by REGAL actors.</p>"
    page = page + "<p><b>25/12 0:00</b> - the site goes camping. See you on the other side.</p>"
    page = page + "</body></html>"
    return page
  end
end

server = RegalServer.new("CampingHome", 8080)
server.serve
