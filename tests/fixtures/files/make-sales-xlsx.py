#!/usr/bin/env python3
# Lookout: HQ for Hermes agents, as a native Omarchy app.
# Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
# Writes sales.xlsx, the workbook the tests open: two visible sheets and a hidden one, a title row above the
# headings, shared and inline strings, dates, money, percentages, a formula with its saved value and one without.
import sys
import zipfile

def part(z, name, text):
    info = zipfile.ZipInfo(name, (2026, 12, 31, 0, 0, 0))
    info.compress_type = zipfile.ZIP_DEFLATED
    z.writestr(info, text)

NS = 'xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" ' \
     'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"'
out = sys.argv[1] if len(sys.argv) > 1 else 'sales.xlsx'
with zipfile.ZipFile(out, 'w') as z:
    part(z, '[Content_Types].xml', '<?xml version="1.0"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"/>')
    part(z, 'xl/workbook.xml', f'<?xml version="1.0"?><workbook {NS}><sheets>'
         '<sheet name="Q4 Sales" sheetId="1" r:id="rId1"/>'
         '<sheet name="Secret" sheetId="2" state="hidden" r:id="rId2"/>'
         '<sheet name="Notes" sheetId="3" r:id="rId3"/></sheets></workbook>')
    part(z, 'xl/_rels/workbook.xml.rels', '<?xml version="1.0"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
         '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/>'
         '<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet2.xml"/>'
         '<Relationship Id="rId3" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet3.xml"/>'
         '</Relationships>')
    part(z, 'xl/sharedStrings.xml', f'<?xml version="1.0"?><sst {NS}>'
         '<si><t>Fourth quarter sales</t></si><si><t>Shop</t></si><si><t>Opened</t></si><si><t>Revenue</t></si>'
         '<si><t>Share</t></si><si><r><t>Main </t></r><r><t>Street</t></r><rPh><t>x</t></rPh></si><si><t>Harbor</t></si>'
         '<si><t>Total</t></si></sst>')
    part(z, 'xl/styles.xml', f'<?xml version="1.0"?><styleSheet {NS}>'
         '<numFmts><numFmt numFmtId="164" formatCode="&quot;$&quot;#,##0.00"/></numFmts>'
         '<cellXfs><xf numFmtId="0"/><xf numFmtId="14"/><xf numFmtId="164"/><xf numFmtId="10"/></cellXfs></styleSheet>')
    part(z, 'xl/worksheets/sheet1.xml', f'<?xml version="1.0"?><worksheet {NS}><sheetData>'
         '<row r="1"><c r="A1" t="s"><v>0</v></c></row>'
         '<row r="2"><c r="A2" t="s"><v>1</v></c><c r="B2" t="s"><v>2</v></c><c r="C2" t="s"><v>3</v></c><c r="D2" t="s"><v>4</v></c></row>'
         '<row r="3"><c r="A3" t="s"><v>5</v></c><c r="B3" s="1"><v>46023</v></c><c r="C3" s="2"><v>1250.5</v></c><c r="D3" s="3"><v>0.6</v></c></row>'
         '<row r="4"><c r="A4" t="s"><v>6</v></c><c r="B4" s="1"><v>45658</v></c><c r="C4" s="2"><v>834</v></c><c r="D4" s="3"><v>0.4</v></c></row>'
         '<row r="5"><c r="A5" t="s"><v>7</v></c><c r="C5" s="2"><f>SUM(C3:C4)</f><v>2084.5</v></c><c r="D5" s="3"><f>SUM(D3:D4)</f></c></row>'
         '</sheetData></worksheet>')
    part(z, 'xl/worksheets/sheet2.xml', f'<?xml version="1.0"?><worksheet {NS}><sheetData>'
         '<row r="1"><c r="A1" t="inlineStr"><is><t>hidden</t></is></c></row></sheetData></worksheet>')
    part(z, 'xl/worksheets/sheet3.xml', f'<?xml version="1.0"?><worksheet {NS}><sheetData>'
         '<row r="1"><c r="A1" t="inlineStr"><is><t>Note</t></is></c><c r="B1" t="inlineStr"><is><t>Done</t></is></c></row>'
         '<row r="2"><c r="A2" t="inlineStr"><is><t>Call the bank</t></is></c><c r="B2" t="b"><v>1</v></c></row>'
         '</sheetData></worksheet>')
