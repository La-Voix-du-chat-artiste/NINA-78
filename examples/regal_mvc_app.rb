# regal_mvc_app.rb — démo MVC « à la Camping » pour REGAL (CP-58,
# DISCOVERY.md §27, REGAL_MVC_CODING_PLAN.md). Lancer via
# tests/run_regal_mvc.sh (concatène examples/regal.rb + ce fichier).
#
# Modèle  : Post (invariant DbC, comme ActiveRecord mais en mémoire)
# Contrôleur : routes + dispatch dans call(env)
# Vues    : méthodes view_* -> String, html_escape pour le HTML

class Post
  invariant title_not_empty: @title.length > 0

  def initialize(title, body)
    @title = title
    @body = body
  end

  def title
    @title
  end

  def body
    @body
  end
end

class MvcApp < RegalApp
  # CP-58 : init paresseux — actor_spawn n'appelle pas initialize.
  def ensure_routes
    if @routes == nil
      @posts = []
      self.route("GET", "/", "index")
      self.route("GET", "/posts", "posts")
      self.route("GET", "/hello", "hello")
    end
  end

  # Contrôleur : dispatch (méthode + path) -> nom d'action, puis
  # if/elsif (pas de dispatch dynamique en NINA-78).
  def call(env)
    self.ensure_routes
    action = self.dispatch(env)
    if action == "index"
      return self.html("<h1>REGAL MVC</h1>", self.view_index)
    end
    if action == "posts"
      return self.html("<h1>Posts</h1>", self.view_posts)
    end
    if action == "hello"
      return [200, [["Content-Type", "text/plain"]], ["hello mvc\n"]]
    end
    return [404, [["Content-Type", "text/html"]], [self.view_404(env)]]
  end

  # Vues
  def view_index
    return "<p><a href=\"/posts\">posts</a></p>"
  end

  def view_posts
    if @posts == nil
      @posts = []
    end
    if @posts.length == 0
      post = Post.new("hello", "first post <b>bold</b>")
      @posts.push([post.title, post.body])
    end
    out = ""
    i = 0
    while i < @posts.length
      pair = @posts[i]
      out = out + "<h2>" + pair[0].html_escape + "</h2><p>" + pair[1].html_escape + "</p>"
      i = i + 1
    end
    return out
  end

  def html(title, body)
    page = "<html><head><title>" + title + "</title></head><body>" + body + "</body></html>"
    return [200, [["Content-Type", "text/html"]], [page]]
  end
end

server = RegalServer.new("MvcApp", 8080)
server.serve
