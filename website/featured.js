'use strict';

(() => {
  const stage = document.querySelector('#featured-stage');
  if (!stage) return;
  const assets = 'assets/featured/';
  const items = [
    { type: 'channel', title: 'DJ XcitMosphere', image: 'dj-xcitmosphere.jpg', url: 'https://youtube.com/@dj_xcitmosphere' },
    { type: 'channel', title: 'UltraLiver', image: 'ultraliver.jpg', url: 'https://www.youtube.com/@ultraliversound' },
    { type: 'channel', title: 'Wunjo', image: 'wunjo.jpg', url: 'https://www.youtube.com/@wunjo7318' },
    { type: 'video', title: 'Goa Gil - Mahashivaratri', author: "SHIMMY AUS'M WOHNZIMMER", id: 'KfekLfRV-NM', playlist: 'PLTrKjfc6N46Q', image: 'KfekLfRV-NM.jpg' },
    { type: 'video', title: 'Tiësto Energy 2000 Tracklist Recreated | Classic Trance Mix', author: '90s & 00s Trance', id: 'bdf_aLEMfQk', image: 'bdf_aLEMfQk.jpg' },
    { type: 'video', title: 'Rage Against the Machine // 24-Minute Beatdrop Visualizer', author: 'Sonophage', id: 'rZSN1L0LHqQ', image: 'rZSN1L0LHqQ.jpg' },
    { type: 'reddit', title: 'BeatDrop by', id: '1y6qz6k', image: 'reddit-1.jpg' },
    { type: 'reddit', title: 'BeatDrop', id: '1ytpj72', image: 'reddit-2.jpg' },
    { type: 'reddit', title: 'BeatDrop 10,000 presets', id: '1yxsn9c', image: 'reddit-3.jpg' }
  ];
  items.forEach(item => {
    if (item.type === 'video') item.url = item.playlist ? 'https://www.youtube.com/playlist?list=' + item.playlist : 'https://www.youtube.com/watch?v=' + item.id;
    if (item.type === 'reddit') item.url = 'https://www.reddit.com/comments/' + item.id + '/';
  });
  let filter = 'all', index = 0, paused = matchMedia('(prefers-reduced-motion: reduce)').matches;
  let timer;
  const pause = document.querySelector('#featured-pause');
  const current = () => items.filter(item => filter === 'all' || item.type === filter || (filter === 'video' && item.type === 'channel'));
  function stop() {
    clearInterval(timer);
    paused = true;
    pause.textContent = 'Play slideshow';
  }
  function start() {
    clearInterval(timer);
    paused = false;
    pause.textContent = 'Pause slideshow';
    timer = setInterval(() => { if (!document.hidden) move(1, false); }, 5000);
  }
  function render() {
    const list = current(), item = list[index];
    stage.replaceChildren();
    const card = document.createElement('article');
    card.className = 'featured-card';
    const title = document.createElement('h3');
    title.textContent = item.title;
    card.append(title);
    if (item.type === 'channel') {
      const row = document.createElement('div');
      row.className = 'featured-profile';
      const img = document.createElement('img');
      img.src = assets + item.image;
      img.alt = item.title + ' channel avatar';
      img.width = 96;
      img.height = 96;
      const p = document.createElement('p');
      p.textContent = item.title === 'UltraLiver' ? 'Featured community visualizer channel.' : item.title === 'Wunjo' ? 'Community creator and longtime visualizer enthusiast.' : 'DJ mixes featuring BeatDrop music visuals.';
      row.append(img, p);
      card.append(row);
    } else {
      const preview = document.createElement(location.protocol !== 'file:' ? 'button' : 'a');
      preview.className = 'featured-preview';
      const img = document.createElement('img');
      img.src = assets + item.image;
      img.alt = item.title + ' preview';
      preview.append(img);
      if (preview.tagName === 'BUTTON') {
        preview.type = 'button';
        preview.setAttribute('aria-label', (item.type === 'reddit' ? 'Open Reddit post ' : 'Play ') + item.title);
        const play = document.createElement('span');
        play.className = 'featured-play';
        play.textContent = '▶';
        play.setAttribute('aria-hidden', 'true');
        preview.append(play);
        preview.addEventListener('click', () => {
          stop();
          const frame = document.createElement('iframe');
          frame.className = item.type === 'reddit' ? 'featured-video featured-reddit' : 'featured-video';
          frame.title = item.title;
          frame.referrerPolicy = 'strict-origin-when-cross-origin';
          frame.allow = 'accelerometer; autoplay; clipboard-write; encrypted-media; gyroscope; picture-in-picture; web-share';
          frame.allowFullscreen = true;
          frame.src = item.type === 'reddit' ? 'https://embed.reddit.com/r/Fractalish/comments/' + item.id + '/' : item.playlist ? 'https://www.youtube.com/embed/videoseries?list=' + item.playlist + '&autoplay=1' : 'https://www.youtube.com/embed/' + item.id + '?autoplay=1';
          preview.replaceWith(frame);
        });
      } else {
        preview.href = item.url;
        preview.target = '_blank';
        preview.rel = 'noopener noreferrer';
      }
      card.append(preview);
      const caption = document.createElement('p');
      caption.textContent = item.type === 'reddit' ? 'Reddit · r/Fractalish' : 'YouTube · ' + item.author;
      card.append(caption);
    }
    const link = document.createElement('a');
    link.className = 'text-link';
    link.href = item.url;
    link.target = '_blank';
    link.rel = 'noopener noreferrer';
    link.textContent = item.type === 'channel' ? 'Visit YouTube channel ↗' : item.type === 'reddit' ? 'View original Reddit post ↗' : item.playlist ? 'Open YouTube playlist ↗' : 'Watch on YouTube ↗';
    card.append(link);
    stage.append(card);
    document.querySelector('#featured-count').textContent = (index + 1) + ' / ' + list.length;
    document.querySelector('#featured-status').textContent = item.title;
  }
  function move(delta, manual = true) {
    if (manual) stop();
    index = (index + delta + current().length) % current().length;
    render();
  }
  document.querySelector('#featured-prev').addEventListener('click', () => move(-1));
  document.querySelector('#featured-next').addEventListener('click', () => move(1));
  document.querySelectorAll('[data-feature-filter]').forEach(button => {
    button.addEventListener('click', () => {
      stop();
      filter = button.dataset.featureFilter;
      index = 0;
      document.querySelectorAll('[data-feature-filter]').forEach(b => b.setAttribute('aria-pressed', String(b === button)));
      render();
    });
  });
  const carousel = stage.closest('.featured-carousel');
  carousel.addEventListener('pointerdown', event => { if (!event.target.closest('#featured-pause')) stop(); });
  carousel.addEventListener('focusin', event => { if (event.target !== pause) stop(); });
  carousel.addEventListener('keydown', event => {
    if (event.key === 'ArrowLeft' || event.key === 'ArrowRight') {
      event.preventDefault();
      move(event.key === 'ArrowLeft' ? -1 : 1);
    }
  });
  pause.addEventListener('click', () => { if (paused) start(); else stop(); });
  render();
  if (!paused) start(); else stop();
})();