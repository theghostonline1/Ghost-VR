// Ghost VR manual: the menu on small screens, and "On this page" following the reader.
(function () {
  var menu = document.querySelector('.menu');
  if (menu) {
    menu.addEventListener('click', function () {
      var open = document.body.classList.toggle('open');
      menu.setAttribute('aria-expanded', open ? 'true' : 'false');
    });
    document.addEventListener('click', function (e) {
      if (document.body.classList.contains('open') && !e.target.closest('.side') && !e.target.closest('.menu')) {
        document.body.classList.remove('open');
        menu.setAttribute('aria-expanded', 'false');
      }
    });
  }
  var links = Array.prototype.slice.call(document.querySelectorAll('.toc a'));
  if (!links.length || !('IntersectionObserver' in window)) return;
  var byId = {};
  links.forEach(function (a) { byId[a.getAttribute('href').slice(1)] = a; });
  var seen = new IntersectionObserver(function (entries) {
    entries.forEach(function (e) {
      if (!e.isIntersecting) return;
      links.forEach(function (a) { a.classList.remove('on'); });
      var a = byId[e.target.id];
      if (a) a.classList.add('on');
    });
  }, {rootMargin: '-70px 0px -70% 0px'});
  Object.keys(byId).forEach(function (id) { var h = document.getElementById(id); if (h) seen.observe(h); });
})();
