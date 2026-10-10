#include <seyrix/acpi.h>
#include <stdint.h>
#include <string.h>
static uint8_t sum(const uint8_t*p,unsigned n){uint8_t s=0;while(n--)s=(uint8_t)(s+*p++);return s;}
static void fix(uint8_t*p,unsigned n){p[9]=0;p[9]=(uint8_t)(0-sum(p,n));}
static void put32(uint8_t*p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(v>>(8*i));}
static void put64(uint8_t*p,uint64_t v){for(unsigned i=0;i<8;++i)p[i]=(uint8_t)(v>>(8*i));}
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
__declspec(dllexport) int phase7e_host_contract(void)
{
    uint8_t f[244]={0};memcpy(f,"FACP",4);put32(f+4,sizeof(f));f[8]=6;put32(f+40,0x1000);f[89]=2;
    f[116]=1;f[117]=8;f[119]=1;put64(f+120,0xcf9);f[128]=6;put32(f+64,0x604);fix(f,sizeof(f));
    struct acpi_platform p={0};CHECK(acpi_parse_fadt(f,sizeof(f),&p)&&p.has_fadt&&p.has_reset&&p.pm1a.address==0x604);
    f[119]=0;fix(f,sizeof(f));p=(struct acpi_platform){0};CHECK(acpi_parse_fadt(f,sizeof(f),&p)&&p.has_reset); /* undefined access => width-derived byte */
    for(uint8_t access=2;access<=4;++access){f[119]=access;fix(f,sizeof(f));p=(struct acpi_platform){0};CHECK(acpi_parse_fadt(f,sizeof(f),&p)&&!p.has_reset);}
    f[119]=1;fix(f,sizeof(f));p=(struct acpi_platform){0};CHECK(acpi_parse_fadt(f,sizeof(f),&p)&&p.has_reset);
    struct acpi_platform saved=p;put32(f+4,115);fix(f,sizeof(f));CHECK(!acpi_parse_fadt(f,sizeof(f),&(struct acpi_platform){0}));
    put32(f+4,sizeof(f));fix(f,sizeof(f));f[20]++;CHECK(!acpi_parse_fadt(f,sizeof(f),&(struct acpi_platform){0}));f[20]--;fix(f,sizeof(f));
    f[116]=2;fix(f,sizeof(f));struct acpi_platform q={0};CHECK(acpi_parse_fadt(f,sizeof(f),&q)&&!q.has_reset);f[116]=1;f[118]=1;fix(f,sizeof(f));q=(struct acpi_platform){0};CHECK(acpi_parse_fadt(f,sizeof(f),&q)&&!q.has_reset);
    uint8_t aml[]={0x08,'_','S','5','_',0x12,0x05,0x02,0x0a,0x05,0x01};uint8_t a=0,b=0;CHECK(acpi_parse_s5(aml,sizeof(aml),&a,&b)&&a==5&&b==1);
    aml[4]='X';CHECK(!acpi_parse_s5(aml,sizeof(aml),&a,&b));aml[4]='_';aml[9]=9;CHECK(!acpi_parse_s5(aml,sizeof(aml),&a,&b));
    CHECK(saved.has_reset);return 0;
}
