#ifndef NATIVE_ERP_STOCK_SCHEMA_H
#define NATIVE_ERP_STOCK_SCHEMA_H

/* Additive schema-v2 objects. Pre-FIFO databases retain their receipt history. */
static const char *const stock_schema[] = {
    "CREATE TABLE item_cost_methods(company TEXT NOT NULL REFERENCES company(code),"
    "item TEXT NOT NULL,cost_method TEXT NOT NULL CHECK(cost_method IN('avg','fifo')),"
    "PRIMARY KEY(company,item));",
    "CREATE TRIGGER cost_method_insert BEFORE INSERT ON item_cost_methods WHEN EXISTS("
    "SELECT 1 FROM stock_ledger WHERE company=NEW.company AND item=NEW.item) BEGIN SELECT RAISE(ABORT,'COST_METHOD_POSTED');END;"
    "CREATE TRIGGER cost_method_update BEFORE UPDATE ON item_cost_methods WHEN EXISTS("
    "SELECT 1 FROM stock_ledger WHERE (company=OLD.company AND item=OLD.item) OR (company=NEW.company AND item=NEW.item))"
    " BEGIN SELECT RAISE(ABORT,'COST_METHOD_POSTED');END;"
    "CREATE TRIGGER cost_method_delete BEFORE DELETE ON item_cost_methods WHEN EXISTS("
    "SELECT 1 FROM stock_ledger WHERE company=OLD.company AND item=OLD.item) BEGIN SELECT RAISE(ABORT,'COST_METHOD_POSTED');END;",
    "CREATE TABLE stock_issues(id INTEGER PRIMARY KEY,company TEXT NOT NULL,item TEXT NOT NULL,"
    "ref TEXT NOT NULL,posting_date TEXT NOT NULL,expense_account TEXT NOT NULL,"
    "qty INTEGER NOT NULL CHECK(typeof(qty)='integer' AND qty>0),"
    "cost_halalas INTEGER NOT NULL CHECK(typeof(cost_halalas)='integer' AND cost_halalas>=0),"
    "after_layer INTEGER NOT NULL REFERENCES stock_ledger(id),journal_ref TEXT NOT NULL,"
    "UNIQUE(company,ref),FOREIGN KEY(company,item) REFERENCES inventory(company,item),"
    "FOREIGN KEY(company,expense_account) REFERENCES accounts(company,code));"
    "CREATE INDEX stock_issue_anchor ON stock_issues(after_layer);",
    "CREATE TABLE stock_issue_layers(company TEXT NOT NULL,ref TEXT NOT NULL,"
    "layer_id INTEGER NOT NULL REFERENCES stock_ledger(id),"
    "qty INTEGER NOT NULL CHECK(typeof(qty)='integer' AND qty>0),"
    "PRIMARY KEY(company,ref,layer_id),FOREIGN KEY(company,ref) REFERENCES stock_issues(company,ref)"
    " DEFERRABLE INITIALLY DEFERRED);"
    "CREATE INDEX stock_issue_layer ON stock_issue_layers(layer_id);"
    "CREATE INDEX stock_receipt_order ON stock_ledger(company,item,id);",
    "CREATE VIEW stock_open_layers AS SELECT l.id,l.company,l.item,l.unit_price_halalas,"
    "l.qty-coalesce((SELECT sum(a.qty) FROM stock_issue_layers a WHERE a.layer_id=l.id),0) "
    "AS remaining_qty FROM stock_ledger l;"
    "CREATE VIEW stock_positions AS SELECT i.company,i.item,i.qty,i.average_halalas,"
    "coalesce(m.cost_method,'avg') AS cost_method,"
    "CASE WHEN m.cost_method='fifo' THEN (SELECT coalesce(sum(a.remaining_qty*a.unit_price_halalas),0)"
    " FROM stock_open_layers a WHERE a.company=i.company AND a.item=i.item)"
    " ELSE i.qty*i.average_halalas END AS value_halalas FROM inventory i LEFT JOIN item_cost_methods m"
    " ON m.company=i.company AND m.item=i.item;",
    "CREATE TRIGGER stock_issues_update BEFORE UPDATE ON stock_issues BEGIN SELECT RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER stock_issues_delete BEFORE DELETE ON stock_issues BEGIN SELECT RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER stock_issue_layers_update BEFORE UPDATE ON stock_issue_layers BEGIN SELECT RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER stock_issue_layers_delete BEFORE DELETE ON stock_issue_layers BEGIN SELECT RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER stock_issue_layers_seal BEFORE INSERT ON stock_issue_layers WHEN EXISTS("
    "SELECT 1 FROM stock_issues WHERE company=NEW.company AND ref=NEW.ref) BEGIN SELECT RAISE(ABORT,'POSTED');END;",
    NULL};
#endif
