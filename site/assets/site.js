// The demo videos play only while on screen, never under "reduce motion",
// and stay paused once the reader pauses one.
if (!matchMedia("(prefers-reduced-motion: reduce)").matches) {
  const seen = new IntersectionObserver((entries) => {
    for (const { target: v, isIntersecting } of entries) {
      if (isIntersecting) {
        if (!v.dataset.stopped) v.play().catch(() => {});
      } else if (!v.paused) {
        v.dataset.auto = "1"; // our pause, not the reader's
        v.pause();
      }
    }
  }, { threshold: 0.25 });
  for (const v of document.querySelectorAll("video")) {
    v.addEventListener("pause", () => {
      if (!v.dataset.auto) v.dataset.stopped = "1";
      delete v.dataset.auto;
    });
    v.addEventListener("play", () => delete v.dataset.stopped);
    seen.observe(v);
  }
}
