// Sets initial body classes for replay/live/local/embed game modes before first paint (external script so game CSP drops 'unsafe-inline').
(function () {
    var q = window.location.search || '';
    if (/(^|[?&])(replay|spectate|live|local)=/.test(q)) document.body.className += ' replay';
    if (/(^|[?&])(replay|spectate|live)=/.test(q) && /(^|[?&])embed=1(&|$)/.test(q)) document.body.className += ' embed';
    if (/(^|[?&])local=/.test(q) && !/(^|[?&])replay=/.test(q)) document.body.className += ' ownfile';
})();
