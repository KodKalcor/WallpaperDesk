// No background playback, tab tracking or host permissions.
chrome.action.onClicked.addListener(() => {
  chrome.tabs.create({url: chrome.runtime.getURL('WallpaperDesk.html')});
});
