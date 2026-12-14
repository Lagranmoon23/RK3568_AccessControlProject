"""将固定阈值测试的 ROC 和分数分布导出为图片，不修改门禁阈值。"""
import json
import sys
from pathlib import Path
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

folder = Path(sys.argv[1])
details = json.loads((folder / 'details.json').read_text())
summary = json.loads((folder / 'summary.json').read_text())
fig, ax = plt.subplots(figsize=(6, 4.5), constrained_layout=True)
roc = details['roc']
ax.plot([r['far'] for r in roc], [r['tpr'] for r in roc], label=f"AUC={summary['auc']:.5f}")
ax.scatter([summary['far']], [1-summary['frr']], label='Fixed threshold 0.50', zorder=3)
ax.set(xlabel='False acceptance rate', ylabel='True acceptance rate', xlim=(0, 1), ylim=(0, 1.01),
       title='LFW cached aligned crops: verification ROC')
ax.grid(alpha=.25)
ax.legend()
fig.savefig(folder / 'roc.png', dpi=160)
plt.close(fig)
fig, ax = plt.subplots(figsize=(6, 4.5), constrained_layout=True)
for same, label in ((True, 'Same identity'), (False, 'Different identities')):
    ax.hist([r['cosine'] for r in details['scores'] if r['same'] == same], bins=45,
            alpha=.55, label=label)
ax.axvline(.5, color='black', linestyle='--', label='Threshold 0.50')
ax.set(xlabel='Cosine similarity', ylabel='Pair count', title='LFW similarity distributions')
ax.legend()
fig.savefig(folder / 'scores.png', dpi=160)
plt.close(fig)
