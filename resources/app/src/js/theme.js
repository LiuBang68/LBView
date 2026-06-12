// ====== 主题切换 ======
function toggleTheme() {
  const current = document.documentElement.getAttribute('data-theme');
  const next = current === 'light' ? 'dark' : 'light';
  document.documentElement.setAttribute('data-theme', next);
  $('btnTheme').textContent = next === 'light' ? '☀️' : '🌙';
  localStorage.setItem('theme', next);
  scheduleFreertosRender();
}

function loadTheme() {
  const saved = localStorage.getItem('theme');
  if (saved) {
    document.documentElement.setAttribute('data-theme', saved);
    $('btnTheme').textContent = saved === 'light' ? '☀️' : '🌙';
  }
  scheduleFreertosRender();
}

