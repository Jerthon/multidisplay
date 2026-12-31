// Um botão de copiar em cada comando. Nasce aqui porque sem JavaScript ele não faria nada.
for (const block of document.querySelectorAll('.code')) {
  const button = document.createElement('button');
  button.type = 'button';
  button.textContent = 'Copiar';
  button.addEventListener('click', async () => {
    await navigator.clipboard.writeText(block.querySelector('code').textContent.trimEnd());
    button.textContent = 'Copiado';
    setTimeout(() => { button.textContent = 'Copiar'; }, 2000);
  });
  block.append(button);
}
