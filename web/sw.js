// Keep the browser's normal network and HTTP revalidation behavior.
// Leave writes, ranges and third-party requests entirely to the browser.
self.addEventListener('fetch', event => {
  const request = event.request;
  if (request.method === 'GET' && !request.headers.has('range') &&
      new URL(request.url).origin === self.location.origin) {
    event.respondWith(fetch(request));
  }
});
