TEMPLATE = subdirs
SUBDIRS = worker dashboard
worker.file = worker.pro
dashboard.file = dashboard.pro
dashboard.depends = worker
