"""Shared plotting helpers. Run the owner scripts from the repository root."""
import csv
from pathlib import Path
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

def read(name):
    with open("results/" + name + ".csv") as src:
        return list(csv.DictReader(src))

def graph(path, title, x, xlabel, ylabel, series):
    fig, ax = plt.subplots(figsize=(8,4.6), layout="constrained")
    ax.set_title(title, loc="left", fontsize=15, fontweight="bold", pad=16)
    ax.set(xlabel=xlabel, ylabel=ylabel, xticks=x)
    ax.grid(axis="y", color="#dce4ed")
    ax.spines[["top","right"]].set_visible(False)
    for (label,y), color, marker in zip(series.items(),["#116369","#bf531b","#554197"],"os^"):
        ax.plot(x,y,label=label,marker=marker,linewidth=2.3,color=color)
    ax.set_ylim(bottom=0)
    if len(series)>1:
        ax.legend(frameon=False)
    path = Path("results") / (path + ".png")
    path.parent.mkdir(parents=True,exist_ok=True)
    fig.savefig(path,dpi=160)
    plt.close(fig)
