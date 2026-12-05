#include "../src/sheet.h"
#include "../src/hash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK failed %s:%d: %s\n",__FILE__,__LINE__,#x);return 1;}}while(0)
static unsigned rd16(const unsigned char*p){return (unsigned)p[0]|((unsigned)p[1]<<8);} static unsigned long rd32(const unsigned char*p){return (unsigned long)p[0]|((unsigned long)p[1]<<8)|((unsigned long)p[2]<<16)|((unsigned long)p[3]<<24);}
static int has_bytes(const unsigned char *z, size_t n, const char *s) {
 size_t m = strlen(s);
 for (size_t i = 0; i + m <= n; i++)
  if (!memcmp(z + i, s, m))
   return 1;
 return 0;
}
static int has_entry(const unsigned char*z,size_t n,const char*name){
 if(n<22)return 0; const unsigned char*e=z+n-22; unsigned count=rd16(e+10); unsigned long off=rd32(e+16);
 for(unsigned i=0;i<count&&off+46<n;i++){unsigned nl=rd16(z+off+28); if(nl==strlen(name)&&!memcmp(z+off+46,name,nl))return 1; off+=46+nl+rd16(z+off+30)+rd16(z+off+32);}
 return 0;
}
int main(void){
 SheetBook*b=sheet_book_new();CHECK(b);int s=sheet_add(b,"Assets");CHECK(s>=0);CHECK(sheet_add(b,"Assets")<0);CHECK(sheet_add(b,"Bad\vName")<0);CHECK(!sheet_set(b,s,2,0,"bad\vtext"));
 CHECK(sheet_set(b,s,0,0,"TAG"));CHECK(sheet_set(b,s,0,1,"Description"));CHECK(sheet_set(b,s,1,0,"KU080158"));CHECK(sheet_set(b,s,1,1,"Microscope, TEST"));
 unsigned rows=0,cols=0;sheet_dimensions(b,s,&rows,&cols);CHECK(rows==2&&cols==2);CHECK(!strcmp(sheet_get(b,s,1,1),"Microscope, TEST"));
 ExportReceipt csv={0},xlsx={0};CHECK(sheet_csv_export(b,s,&csv));CHECK(csv.length==46);CHECK(strstr(csv.data,"TAG,Description\r\n")!=NULL);CHECK(strstr(csv.data,"KU080158,\"Microscope, TEST\"\r\n")!=NULL);
 char digest[65];CHECK(hash_sha256(csv.data,csv.length,digest)&&!strcmp(digest,csv.sha256));
 for(int i=0;i<3;++i){char nm[8];snprintf(nm,sizeof nm,"S%d",i);int x=sheet_add(b,nm);CHECK(x>=0);CHECK(sheet_set(b,x,0,0,"x"));}
 CHECK(sheet_xlsx_export(b,&xlsx));CHECK(xlsx.length>100);CHECK(!memcmp(xlsx.data,"PK\x03\x04",4));
 CHECK(has_entry((unsigned char*)xlsx.data,xlsx.length,"[Content_Types].xml"));CHECK(has_entry((unsigned char*)xlsx.data,xlsx.length,"xl/workbook.xml"));CHECK(has_entry((unsigned char*)xlsx.data,xlsx.length,"xl/worksheets/sheet1.xml"));
 CHECK(has_bytes((unsigned char*)xlsx.data,xlsx.length,"Microscope, TEST"));CHECK(hash_sha256(xlsx.data,xlsx.length,digest)&&!strcmp(digest,xlsx.sha256));
 export_free(&csv);export_free(&xlsx);sheet_book_free(b);return 0;
}
