# CP-58 : String#html_escape — & < > " -> entités HTML.
puts("<b>&\"x\"</b>".html_escape)
puts("plain".html_escape)
