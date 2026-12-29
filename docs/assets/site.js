const statusMessage = document.querySelector("#copy-status");

if (navigator.clipboard) {
  for (const button of document.querySelectorAll("[data-copy]")) {
    button.hidden = false;
    button.addEventListener("click", async () => {
      const snippet = document.getElementById(button.dataset.copy);
      try {
        await navigator.clipboard.writeText(snippet.textContent);
        statusMessage.textContent = "Copied to clipboard.";
        button.textContent = "Copied";
      } catch {
        statusMessage.textContent = "Could not copy. Select the code and copy it manually.";
        button.textContent = "Copy failed";
      }
      setTimeout(() => { button.textContent = "Copy"; }, 1800);
    });
  }
}
