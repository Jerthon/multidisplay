#!/bin/bash
# Leva a janela de ensaio para a segunda tela como a pessoa a levaria, pela função do atalho
# Super+Shift+seta, e só termina quando ela para lá. O GNOME guarda o lugar que a pessoa escolheu, mas uma
# janela em tela cheia ainda pode voltar para a principal quando as telas mudam de lugar.
# Com vários aparelhos, recebe o nome da saída, que também é o título da janela.
titulo=${1:-segunda}
destino='Main.layoutManager.monitors.findIndex((_, index) => index !== Main.layoutManager.primaryIndex)'
[ -n "${1:-}" ] && destino="global.backend.get_monitor_manager().get_monitor_for_connector('$1')"
firme=0
for _ in $(seq 100); do
    if gdbus call --session --dest org.gnome.Shell --object-path /org/gnome/Shell --method org.gnome.Shell.Eval "(() => {
        const target = $destino;
        const ours = global.get_window_actors().map(a => a.meta_window).find(w => w.get_title() === '$titulo');
        if (!ours || target < 0) return false;
        ours.move_to_monitor(target);
        return ours.get_monitor() === target;
    })()" | grep -q "'true'"; then
        ((++firme == 6)) && exit 0
    else
        firme=0
    fi
    sleep 0.05
done
exit 1
