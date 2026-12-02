/***************************************************************************
    Copyright (C) 2026   Walter Pirri

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public
    License along with this library; if not, write to the Free Software
    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 ***************************************************************************/
#include "wifi.h"

#include <xc.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>

#include "../defines.h"
#include "uart1.h"
#include "../log.h"
#include "../config.h"
#include "../misc/strfunc.h"
#include "../sd/fsio.h"
#include "../http.h"
#include "../io.h" /* Solo para I/O */

#define __NO__DEBUG_WIFI__

#define WIFI_RESET_SetHigh()    (LATBSET=(1<<13))
#define WIFI_RESET_SetLow()     (LATBCLR=(1<<13))
#define UART_INIT				UART1_Init
#define UART_WRITE              UART1_Write
#define UART_OVERFLOW           UART1_Overflow
#define UART_ISRXREADY          UART1_IsRxReady
#define UART_READ               UART1_Read

volatile unsigned int g_wifi_c_timer_count;
int g_wifi_c_mode;
int g_wifi_c_go_mode;
int g_wifi_c_sta_conectado;
char g_wifi_c_hw_mac[13];
unsigned char g_wifi_soporte_ssl;
char g_at_version[256];
char g_sdk[256];
int g_wifi_signal_level;

char g_wifi_select_ap_ssid[33];
char g_wifi_select_ap_mac[18];
int  g_wifi_select_ap_signal_level;
char g_wifi_current_ap_ssid[33];
char g_wifi_current_ap_mac[18];
int  g_wifi_current_ap_signal_level;
unsigned int g_contador_mala_senal;
unsigned int g_contador_error_conexion;
unsigned int g_contador_error_wifi_init;


void WifiWrite( const char *buffer );
void WifiWriteLine( const char *line );
int WifiReadAt( char *data, unsigned int max_data, char at, int to );
int WifiReadCount( char *data, unsigned int count, int to );
void WiFiWait(int t);
int WiFiCheckUnsolMsg(char* msg);
int WiFiCommand(const char* cmd, const char* wait, int to);
void WiFiReadUnsolIPD(const char* msg);

/* ************************************************************************* */
void WiFiInit( void )
{
    g_wifi_c_mode = 0;
    g_wifi_c_go_mode = 0;
    g_wifi_c_sta_conectado = 0;
    g_wifi_soporte_ssl = 0;
    g_wifi_signal_level = 0;
    g_wifi_select_ap_ssid[0] = 0;
    g_wifi_select_ap_mac[0] = 0;
    g_wifi_select_ap_signal_level = 0;
    g_wifi_current_ap_ssid[0] = 0;
    g_wifi_current_ap_mac[0] = 0;
    g_wifi_current_ap_signal_level = 0;
    g_contador_mala_senal = 0;
    g_contador_error_conexion = 0;
    g_contador_error_wifi_init = 0;
    
    // Reset
    TRISBbits.TRISB13 = 0;
    ODCBbits.ODCB13 = 1;

    UART_INIT();
}

void WiFiTimer( void )
{
    /* 100 int c/seg */
    if(g_wifi_c_timer_count) g_wifi_c_timer_count--;
}

void WiFiTask( void )
{

    
}

int WiFiStart( void )
{
    LogMessage("[WIFI] Start");
    
    g_wifi_current_ap_signal_level = 0; 
    g_wifi_current_ap_ssid[0] = 0;
    g_wifi_current_ap_mac[0] = 0;
    g_wifi_c_mode = 0;
    /* Reseteo el módulo. Bajo y subo el pin de reset */
    WIFI_RESET_SetLow();
    WiFiWait(50);
    WIFI_RESET_SetHigh();
    /* Leo y descarto lo que pueda tirar cuando levanta */
    WifiReadCount(NULL, 9999, 250);
    /* Trato de volverlo a fábrica y espero ready 10 seg */
    if(WiFiCommand("AT+RESTORE", "ready", 1000) < 0)
    {
        g_contador_error_wifi_init++;
        return (-1);
    }
    /* ECHO OFF */
    if(WiFiCommand("ATE0", "OK", 150) < 0)
    {
        g_contador_error_wifi_init++;
        return (-1);
    }
    /* Version */
    if(WiFiCommand("AT+GMR", "OK", 300) < 0)
    {
        g_contador_error_wifi_init++;
        return (-1);
    }
    /* Check soporte SSL */
    g_wifi_soporte_ssl = 1;
    if(WiFiCommand("AT+CIPSSLCCONF?", "OK", 150) < 0)
    {
        LogMessage("[WIFI] SSL no disponible");    
        g_wifi_soporte_ssl = 0;
    }
    else
    {
        LogMessage("[WIFI] SSL disponible");    
        g_wifi_soporte_ssl = 1;
    }
    /* Seteo el modo AP+ST para poder tomar las MAC */
    if(WiFiCommand("AT+CWMODE=3", "OK", 150) < 0)
    {
        g_contador_error_wifi_init++;
        return (-1);
    }
    /* Obtengo la MAC */
    if(WiFiCommand("AT+CIFSR", "OK", 150) < 0)
    {
        g_contador_error_wifi_init++;
        return (-1);
    }
    /* Me quedo en Modo 0 - Puede devolver error*/
    WiFiCommand("AT+CWMODE=0", "OK", 150);
    
    g_contador_mala_senal = 0;
    g_contador_error_conexion = 0;
    g_contador_error_wifi_init = 0;

    return 0;
}

int WiFiMode( void )
{
    return g_wifi_c_mode;
}

int WiFiConectado( void )
{
    if(g_wifi_current_ap_ssid[0]) return 1;
    else return 0;
}

int WiFiStaConectado( void )
{
    return g_wifi_c_sta_conectado;
}

int WiFiSetMode(int mode)
{
    char cmd[128];
    
    char wifi_pass[33];

    if(mode != WIFI_MODE_AP && mode != WIFI_MODE_ST ) return (-1);

    g_wifi_current_ap_signal_level = 0; 
    g_wifi_current_ap_ssid[0] = 0;
    g_wifi_current_ap_mac[0] = 0;
    g_wifi_c_mode = 0;
    
    if(mode == WIFI_MODE_AP)
    {
        LogMessage("[WIFI] Modo Access Point");
    }
    else
    {
        LogMessage("[WIFI] Modo Station");
    }

    /* Apago cualquier LISTEN que pueda haber - Puede dar error */
    WiFiCommand("AT+CIPSERVER=0", "OK", 150);
    /* Si estaba en otro modo me muevo al 0 - Puede dar error*/
    WiFiCommand("AT+CWMODE=0", "OK", 150);
    /* Seteo el modo */
    sprintf(cmd, "AT+CWMODE=%i", mode);
    if(WiFiCommand(cmd, "OK", 150) < 0) return (-1);
    /* Multiconexion 0=no 1=si*/
    if(WiFiCommand("AT+CIPMUX=1", "OK", 150) < 0) return (-1);

    /* Solo para AP */
    if(mode == WIFI_MODE_AP)
    {
        sprintf(cmd, "AT+CWSAP=\"WiFi-%s-%s\",\"\",1,0,4,0", WIFI_HW_Name, &g_wifi_c_hw_mac[6]);
        if(WiFiCommand(cmd, "OK", 150) < 0)
        {
            if(WiFiCommand(cmd, "OK", 150) < 0) return (-1);
        }
        /* Max conexiones */
        if(WiFiCommand("AT+CIPSERVERMAXCONN=1", "OK", 150) < 0) return (-1);
        /* LISTEN en port 80 */
        if(WiFiCommand("AT+CIPSERVER=1,80", "OK", 150) < 0) return (-1);
    }

    /* Solo para ST */
    if(mode == WIFI_MODE_ST)
    {
        /* Reconexión automática */
        if(WiFiCommand("AT+CWAUTOCONN=1", "OK", 150) < 0) return (-1);
        /* Busco el mejor AP */
        if(WiFiScan() == 0)
        {
            /* Copio la clave del AP que corresponda */
            if( !strcmp(g_wifi_config.u.config.wifi_ap1, g_wifi_select_ap_ssid))
            {
                strcpy(wifi_pass, g_wifi_config.u.config.wifi_ap1_pass);
            }
            else
            {
                strcpy(wifi_pass, g_wifi_config.u.config.wifi_ap2_pass);
            }
        }
        else
        {
            /* Elijo el primero o el segundo */
            if(g_wifi_config.u.config.wifi_ap1[0])
            {
                g_wifi_select_ap_signal_level = 0; 
                strcpy(g_wifi_select_ap_ssid, g_wifi_config.u.config.wifi_ap1);
                g_wifi_select_ap_mac[0] = 0;
                strcpy(wifi_pass, g_wifi_config.u.config.wifi_ap1_pass);
            }
            else
            {
                g_wifi_select_ap_signal_level = 0; 
                strcpy(g_wifi_select_ap_ssid, g_wifi_config.u.config.wifi_ap1);
                g_wifi_select_ap_mac[0] = 0;
                strcpy(wifi_pass, g_wifi_config.u.config.wifi_ap2_pass);
            }
        }
        
        /*
         *    AT+CWJAP=<ssid>,<pwd>[,<bssid>]
         */
        /* Armo la conexion */
        LogMessage("[WifiTaskSTMode] Conectando con AP1 %s - %s - %s.",
                g_wifi_select_ap_ssid, g_wifi_select_ap_mac, wifi_pass);
        sprintf(cmd, "AT+CWJAP=\"%s\",\"%s\"",
            g_wifi_select_ap_ssid, wifi_pass);
        /* Si tengo una MAC preferida la agrego */
        if(g_wifi_select_ap_mac[0] != 0)
        {
            strcat(cmd, ",\"");
            strcat(cmd, g_wifi_select_ap_mac);
            strcat(cmd, "\"");
        }
        /* */
        if(WiFiCommand(cmd, "OK", 1000) < 0) return (-1);
        /* IP y MAC cuando conecte va a devolver la IP */
        if(WiFiCommand("AT+CIFSR", "OK", 300) < 0) return (-1);
       
    }
    g_wifi_c_mode = mode;
    return 0;
}

void WiFiCheckUnsol( void )
{
    char buffer[256];
    
    if(WifiReadAt(buffer, 255, '\n', 2) > 0)
    {
        WiFiCheckUnsolMsg(buffer);
    }
}

const char* WiFiMAC( void )
{
    return ((const char*)(&g_wifi_c_hw_mac[0]));
}

const char* WiFiAT( void )
{
    return ((const char*)(&g_at_version[0]));
}

const char* WiFiSDK( void )
{
    return ((const char*)(&g_sdk[0]));
}

void WifiWrite( const char *buffer )
{
    if(buffer)
    {
#ifdef __DEBUG_WIFI__
        LogMessage("[WifiWrite] [%-.100s]", buffer);
#endif
        while(*buffer)
        {
            UART_WRITE((uint8_t)*buffer);
            buffer++;
        }
    }
}

void WifiWriteLine( const char *line )
{
    if(line)
    {
#ifdef __DEBUG_WIFI__
        LogMessage("[WifiWriteLine] [%-.100s]", line);
#endif
        while(*line)
        {
            UART_WRITE((uint8_t)*line);
            line++;
        }
    }
    UART_WRITE('\r');
    UART_WRITE('\n');
}

int WifiReadAt( char *data, unsigned int max_data, char at, int to )
{
    unsigned int read_len = 0;
    char ch = at+1;
    
    if(UART_OVERFLOW())
    {
        LogMessage("[WifiReadAt] UART OVERFLOW!!!");
        return (-1);
    }

    g_wifi_c_timer_count = to;
    do {
        CLRWDT();
        while( UART_ISRXREADY() && ch != at && read_len < max_data && g_wifi_c_timer_count > 0)
        {
            CLRWDT();
            ch = UART_READ();
            if(data/* && ch != 0x0d && ch != 0x0a*/)
            {
                /* Extiendo el tiempo cada vez que recibo algo válido */
                if(g_wifi_c_timer_count < to) g_wifi_c_timer_count++;
                *data = ch;
                data++;
            }
            read_len++;
        }
    } while (ch != at && read_len < max_data && g_wifi_c_timer_count > 0);

    if(g_wifi_c_timer_count == 0) return (-1);

    if(data) *data = 0;
    return read_len;
}

int WifiReadCount( char *data, unsigned int count, int to )
{
    unsigned int read_count = 0;
    char ch;
    
    if(UART_OVERFLOW())
    {
        LogMessage("[WifiReadCount] UART OVERFLOW!!!");
        return (-1);
    }

#ifdef __DEBUG_WIFI__
    LogMessage("[WifiReadCount] Leyendo %i bytes por %i cent", count, to);
#endif

    g_wifi_c_timer_count = to;
    do {
        CLRWDT();
        while( UART_ISRXREADY() && read_count < count && g_wifi_c_timer_count > 0)
        {
            CLRWDT();
            ch = UART_READ();
            if(data)
            {
                /* Extiendo el tiempo cada vez que recibo algo válido */
                if(g_wifi_c_timer_count < to) g_wifi_c_timer_count++;
                *data = ch;
                data++;
            }
            read_count++;
        }
    } while (read_count < count && g_wifi_c_timer_count > 0);
    
    if(g_wifi_c_timer_count == 0) return (read_count)?read_count:(-1);

    return read_count;
}

void WiFiWait(int t)
{
    g_wifi_c_timer_count = t;
    while(g_wifi_c_timer_count > 0)
    {
        CLRWDT();
    }
}

int WiFiCheckUnsolMsg(char* msg)
{
    char str_tmp[128];
    int i, j;
    
#ifdef __DEBUG_WIFI__
    LogMessage("[WIFI] Unsol [%s]", msg);
#endif

    if( !memcmp(msg, "+IPD", 4))
    {
        WiFiReadUnsolIPD(msg);
    }
    else if( !memcmp(msg, "WIFI CONNECTED", 14))
    {
        /* ST Conectada al Router */
    }
    else if( !memcmp(msg, "WIFI GOT IP", 11))
    {
        /* IP obtenida del Router */
        g_wifi_current_ap_signal_level = g_wifi_select_ap_signal_level; 
        strcpy(g_wifi_current_ap_ssid, g_wifi_select_ap_ssid);
        strcpy(g_wifi_current_ap_mac, g_wifi_select_ap_mac);
    }
    else if( !memcmp(msg, "WIFI DISCONNECTED", 17))
    {
        /* Desconectado del Router */
        g_wifi_current_ap_signal_level = 0; 
        g_wifi_current_ap_ssid[0] = 0;
        g_wifi_current_ap_mac[0] = 0;
    }
    else if( !memcmp(msg, "+STA_CONNECTED", 8))
    {
        /* Cliente conectado al AP */
        g_wifi_c_sta_conectado = 1;
    }
    else if( !memcmp(msg, "+STA_DISCONNECTED", 8))
    {
        /* Cliente desconectado del AP */
        g_wifi_c_sta_conectado = 0;
    }
    else if( !memcmp(msg, "+CIFSR:", 7))
    {
        if( !memcmp((char*)(msg+7), "STAMAC", 6))
        {
            LogMessage("[WiFi] MAC %.17s", (char*)(msg+15));
            g_wifi_c_hw_mac[0]  = *(msg+15);
            g_wifi_c_hw_mac[1]  = *(msg+16);
            g_wifi_c_hw_mac[2]  = *(msg+18);
            g_wifi_c_hw_mac[3]  = *(msg+19);
            g_wifi_c_hw_mac[4]  = *(msg+21);
            g_wifi_c_hw_mac[5]  = *(msg+22);
            g_wifi_c_hw_mac[6]  = *(msg+24);
            g_wifi_c_hw_mac[7]  = *(msg+25);
            g_wifi_c_hw_mac[8]  = *(msg+27);
            g_wifi_c_hw_mac[9]  = *(msg+28);
            g_wifi_c_hw_mac[10] = *(msg+30);
            g_wifi_c_hw_mac[11] = *(msg+31);
            g_wifi_c_hw_mac[12] = 0;
        }
        else if( !memcmp((char*)(msg+7), "STAIP", 5))
        {
            if(strlen((char*)(msg+14)))
            {
                if(strchr(((char*)(msg+14)), '\"'))
                {
                    *((char*)strchr(((char*)(msg+14)), '\"')) = 0;
                }                    
                   
                LogMessage("[WiFi] IP %s", (char*)(msg+14) );
            }
        }
    }
    else if( !memcmp(msg, "+CWJAP:", 7))
    {
        char str_tmp[256];
        
        /* +CWJAP:"SSID","MAC",CH,LVL,0 */
        LogMessage("[WiFi] %s", msg);
        /*
         Interpretación del RSSI (dBm):
            -30 a -60 dBm: Señal excelente / muy buena.
            -60 a -75 dBm: Señal buena / aceptable.
            -75 a -85 dBm: Señal débil, propensa a desconexiones o baja velocidad.
            Peor de -85 dBm: Señal muy mala o al límite de desconexión.
        */
        if(str_section(msg, ',', 3, str_tmp))
        {
            g_wifi_signal_level = atoi(str_tmp);
            /* Cuento las veces con mala señal */
            if( g_wifi_signal_level < (-75) )
            {
                g_contador_mala_senal++;
            }
            else
            {
                g_contador_mala_senal = 0;
            }
        }
    }
    else if( !memcmp(msg, "+CWLAP:", 7))
    {
        /* +CWLAP:(4,"SSID",LVL,"MAC",13,-7,0,5,3,7,0)
           +CWLAP:(4,"872e",-60,"78:98:e8:d6:69:3f",13,-7,0,5,3,7,0)
         */
        LogMessage("[WiFi] %s", msg);
        /* Me guardo la MAC con mejor señal */
        /* El primero que llega */
        if(str_section(msg, ',', 2, str_tmp))
        {
            if(g_wifi_select_ap_signal_level == 0 || atoi(str_tmp) > g_wifi_select_ap_signal_level )
            {
                g_wifi_select_ap_signal_level = atoi(str_tmp);
                /* Copio el SSID sin las comillas */
                if(str_section(msg, ',', 1, str_tmp))
                {
                    i = 0;
                    j = 0;

                    while(str_tmp[i])
                    {
                        if(str_tmp[i] != '\"')
                        {
                            g_wifi_select_ap_ssid[j] = str_tmp[i];
                            j++;
                        }
                        i++;
                    }
                    g_wifi_select_ap_ssid[j] = 0;
                }                
                /* Copio la MAC sin las comillas */
                if(str_section(msg, ',', 3, str_tmp))
                {
                    i = 0;
                    j = 0;

                    while(str_tmp[i])
                    {
                        if(str_tmp[i] != '\"')
                        {
                            g_wifi_select_ap_mac[j] = str_tmp[i];
                            j++;
                        }
                        i++;
                    }
                    g_wifi_select_ap_mac[j] = 0;
                }                
            }
        }
    }
    else if( !memcmp(msg, "AT version:", 11))
    {
        LogMessage("[WiFi] %s", msg);
        strcpy(g_at_version, &msg[11]);
    }
    else if( !memcmp(msg, "SDK version:", 12))
    {
        LogMessage("[WiFi] %s", msg);
        strcpy(g_sdk, &msg[12]);
    }
    
    return 0;
}

int WiFiCommand(const char* cmd, const char* wait, int to)
{
    char buffer[256];

    LogMessage("[WiFiCommand] Cmd: [%s] Wait: [%s] To: %i cent", cmd, wait, to);
    
    WifiWriteLine(cmd);
    do
    {
        if(WifiReadAt(buffer, 255, '\n', to) < 0)
        {
            LogMessage("[WiFiCommand] TIMEOUT: Esperando [%s] de comando [%s]", wait, cmd);
            return (-1);
        }
        if( !strstr(buffer, wait))
        {
#ifdef __DEBUG_WIFI__
            LogMessage("[WiFiCommand] Recibido: [%s]", buffer);
#endif
            if( !memcmp(buffer, "ERROR", 5))
            {
                LogMessage("[WiFiCommand] Recibido [ERROR] Esperando [%s] de comando [%s]", wait, cmd);
                return (-1);
            }
            /*
            else if( !memcmp(buffer, "ALREADY CONNECTED", 17))
            {
                LogMessage("[WIFI] Deconectando y Reintentando [%s]", cmd);
                WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
                WifiWriteLine(cmd);
                continue;
            }
            */
            WiFiCheckUnsolMsg(buffer);
        }
    } while( !strstr(buffer, wait));
#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiCommand] %s -> %s", cmd, wait);
#endif
    return 0;
}

int WiFiQueryHost(const char* host, int port, const char* send_msg, char* recv_msg)
{
    char cmd[WIFI_BUFFER_LEN+1];
    char str_tmp[256];
    int data_len = 0;
    int recv_len = 0;
    int rc;
    char* p;
    char* p_ipd;
    unsigned long content_length = 0;
    unsigned long total_escrito = 0;
    int wait_to_read;
    int closed = 0;

#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiQueryHost] Enviando %i bytes a %s:%i", strlen(send_msg), host, port);
#endif
    
    if(WiFiConectado() == 0)
    {
        LogMessage("[WiFiQueryHost]WiFi no conectado");
        return (-1);
    }
    LED_Verde_SetHigh();
    
    /* Conexión */
    sprintf(cmd, "AT+CIPSTART=0,\"%s\",\"%s\",%i",
            (g_wifi_config.u.config.enable_https)?"SSL":"TCP", host, port);
    if(WiFiCommand(cmd, "OK", 1000) < 0)
    {
        WiFiCommand("AT+CIPCLOSE=0", "OK", 50);
        if(WiFiCommand(cmd, "OK", 1000) < 0)
        {
            WiFiCommand("AT+CIPCLOSE=0", "OK", 50);
            
            LED_Verde_SetLow();
            
            LogMessage("[WiFiQueryHost] Time-Out intentando conectar con %s:%i", host, port);
            g_contador_error_conexion++;
            return (-1);
        }
    }
    g_contador_error_conexion = 0;
    /* Send */
    sprintf(cmd, "AT+CIPSEND=0,%d", strlen(send_msg));
    WifiWriteLine(cmd);
    /* Espero el prompt para enviar los datos */
    if(WifiReadAt(NULL, 9999, '>', 1000) < 0)
    {
        LED_Verde_SetLow();
        LogMessage("[WiFiQueryHost] Time-Out esperando enviar datos");
        WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
        return (-1);
    }
    if(WiFiCommand(send_msg, "SEND OK", 1000) < 0)
    {
        LED_Verde_SetLow();
        LogMessage("[WiFiQueryHost] Time-Out esperando SEND OK");
        WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
        return (-1);
    }

    /*
        [+IPD,0,147:HTTP/1.1 200 OK]
        [date: Tue, 02 Jun 2026 21:15:09 GMT]
        [server: uvicorn]
        [content-length: 22]
        [content-type: application/json]     

        +IPD,0,324:HTTP/1.1 200 OK\r\n
        date: Sun, 07 Jun 2026 21:13:20 GMT\r\n
        server: uvicorn\r\n
        content-type: application/octet-stream\r\n
        accept-ranges: bytes\r\n
        content-disposition: attachment; filename="domtouch.hex"\r\n
        content-length: 234753\r\n
        last-modified: Fri, 05 Jun 2026 16:08:43 GMT\r\n
        etag: "143788c1e6107729cd29afe54f569547"\r\n
        connection: close\r\n
        \r\n
    */
#ifdef __DEBUG_WIFI__    
    LogMessage("[WiFiQueryHost] Esperando respuesta");
#endif
    /* Recibo la cabecera IPD o el close (250 = 2500ms para tolerar retransmision TCP en WiFi) */
    wait_to_read = 250;
    while( (rc = WifiReadAt(cmd, WIFI_BUFFER_LEN, '\n', wait_to_read)) >= 0)
    {
        cmd[rc] = 0;
        #ifdef __DEBUG_WIFI__    
            LogMessage("[WiFiQueryHost] rc = %i", rc);
        #endif
        if( !memcmp(cmd, "+IPD", 4))
        {
            wait_to_read = 100;
            #ifdef __DEBUG_WIFI__    
                LogMessage("[WiFiQueryHost] Recibido +IPD");
            #endif
            if(str_section(cmd, ',', 2, str_tmp))
            {
                data_len = atoi(str_tmp);
            }
            if(strchr(cmd, ':'))
            {
                p = ((char*)(strchr(cmd, ':')+1));
                recv_len = strlen(p);
                if(recv_msg)
                {
                    strcpy(recv_msg, p);
                    recv_msg += recv_len;
                }
            }
        }
        else if( cmd[0] == '\r' && cmd[1] == '\n' && data_len )
        {
            #ifdef __DEBUG_WIFI__    
                LogMessage("[WiFiQueryHost] Recibido CR+LF");
            #endif
            recv_len += rc;
            if(recv_msg)
            {
                strcpy(recv_msg, cmd);
                recv_msg += rc;
            }
            break;
        }
        else if(recv_len)
        {
            recv_len += rc;
            if(recv_msg)
            {
            #ifdef __DEBUG_WIFI__    
                LogMessage("[WiFiQueryHost] Agregando a recv_msg");
            #endif
                strcpy(recv_msg, cmd);
                recv_msg += rc;
            }

            /* Tomo datos de la cabecera HTTP */
            /* Parseo la cabacara http */
            if(HTTPGetHeadData(cmd, "Content-Length", str_tmp))
            {
#ifdef __DEBUG_WIFI__
                LogMessage("[WiFiQueryHost] Content-Length [%s]", str_tmp);
#endif
                content_length = atol(str_tmp);
            }

        }
    }

    /* Se terminó de recibir la cabecera HTTP */
#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiQueryHost] Fin cabecera. Recibiendo datos de %i bytes", content_length);
#endif

    if(data_len == 0)
    {
        LED_Verde_SetLow();
        LogMessage("[WiFiQueryHost] Time-Out esperando +IPD de %s:%i", host, port);
        WiFiCommand("AT+CIPCLOSE=0", "OK", 10);
        return (-1);
    }

    do
    {
        /* Recibo los datos */
        wait_to_read = 150;
        while(recv_len < data_len)
        {
            rc = WifiReadCount(cmd, ((data_len-recv_len)<WIFI_BUFFER_LEN)?(data_len-recv_len):WIFI_BUFFER_LEN, wait_to_read);
            wait_to_read = 50;
            if(rc < 0)
            {
                LogMessage("[WiFiQueryHost] Time-Out faltando %i bytes", (data_len - recv_len));
                break;
            }
            cmd[rc] = 0;
            recv_len += rc;
            if(recv_msg)
            {
                memcpy(recv_msg, cmd, rc);
                recv_msg += rc;
                *recv_msg = 0;
            }

#ifdef __DEBUG_WIFI__
            LogMessage("[WiFiQueryHost] Recibidos %i bytes [%-40.40s]...", rc, cmd);
#endif
            /* Escribir cmd x rc bytes al archivo */
            total_escrito += rc;
        }

        /* Si ya se recibio todo el Content-Length anunciado, salir sin esperar timeout extra */
        if(content_length > 0 && total_escrito >= content_length)
        {
            break;
        }
    
        rc = WifiReadCount(cmd, 16, wait_to_read);
        if(rc > 0)
        {
            cmd[rc] = 0;
#ifdef __DEBUG_WIFI__
            LogMessage("[WiFiQueryHost] Recibidos %i bytes [%-40.40s]...", rc, cmd);
#endif
            p_ipd = strstr(cmd, "+IPD");
            if(p_ipd)
            {
                if(str_section(p_ipd, ',', 2, str_tmp))
                {
                    data_len = atoi(str_tmp);
                }
                if(strchr(p_ipd, ':'))
                {
                    p = ((char*)(strchr(p_ipd, ':')+1));
                    recv_len = rc - ((int)(p - &cmd[0]));

                    /* Escribir p x rc - ((int)(p - &cmd[0])) bytes al archivo */
                    total_escrito += recv_len;
                    if(recv_msg)
                    {
                        memcpy(recv_msg, p, recv_len);
                        recv_msg += recv_len;
                        *recv_msg = 0;
                    }
                }                
            }
            else if( !memcmp(cmd, "0,CLOSED", 8))
            {
                closed = 1;
            }
            else if(content_length == total_escrito)
            {
                break;
            }
            else
            {
                LogMessage("[WiFiQueryHost] ERROR esperando cabecera +IPD");
                break;
            }
        }
    } while (rc >= 0);    
    
#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiQueryHost] Recibido %lu de %lu bytes de datos",
                total_escrito, content_length);
#endif

    LED_Verde_SetLow();

    if(closed == 0)
    {
        /* Me aseguro el Close */
        WiFiCommand("AT+CIPCLOSE=0", "OK", 10);
    }

    return recv_len;
}

int WiFiQueryHostToFile(const char* host, int port, const char* send_msg, const char* filename)
{
    char cmd[WIFI_BUFFER_LEN+1];
    char str_tmp[256];
    char real_filename[256];
    int data_len = 0;
    int recv_len = 0;
    int rc;
    char *p, *q;
    char* p_ipd;
    unsigned long content_length = 0;
    unsigned long total_escrito = 0;
    bool http_200_ok = false;
    FSFILE* f;
    int wait_to_read;
    int closed = 0;

    real_filename[0] = 0;
    
#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiQueryHostToFile] Descargando archivo [%s]", filename);
#endif
    
    if(WiFiConectado() == 0)
    {
        LogMessage("[WiFiQueryHostToFile] WiFi no conectado");
        return (-1);
    }
    
    /* Conexión */
    sprintf(cmd, "AT+CIPSTART=0,\"%s\",\"%s\",%i",
            (g_wifi_config.u.config.enable_https)?"SSL":"TCP", host, port);
    if(WiFiCommand(cmd, "OK", 1000) < 0)
    {
        LogMessage("[WiFiQueryHostToFile] Time-Out intentando conectar con %s:%i", host, port);
        return (-1);
    }
    /* Send */
    sprintf(cmd, "AT+CIPSEND=0,%d", strlen(send_msg));
    WifiWriteLine(cmd);
    /* Espero el prompt para enviar los datos */
    if(WifiReadAt(NULL, 9999, '>', 500) < 0)
    {
        LogMessage("[WiFiQueryHostToFile] Time-Out esperando enviar datos");
        WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
        return (-1);
    }
    if(WiFiCommand(send_msg, "SEND OK", 1000) < 0)
    {
        LogMessage("[WiFiQueryHostToFile] Time-Out esperando SEND OK");
        WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
        return (-1);
    }

    /*
        [+IPD,0,147:HTTP/1.1 200 OK]
        [date: Tue, 02 Jun 2026 21:15:09 GMT]
        [server: uvicorn]
        [content-length: 22]
        [content-type: application/json]     

        +IPD,0,324:HTTP/1.1 200 OK\r\n
        date: Sun, 07 Jun 2026 21:13:20 GMT\r\n
        server: uvicorn\r\n
        content-type: application/octet-stream\r\n
        accept-ranges: bytes\r\n
        content-disposition: attachment; filename="domtouch.hex"\r\n
        content-length: 234753\r\n
        last-modified: Fri, 05 Jun 2026 16:08:43 GMT\r\n
        etag: "143788c1e6107729cd29afe54f569547"\r\n
        connection: close\r\n
        \r\n
    */
#ifdef __DEBUG_WIFI__    
    LogMessage("[WiFiQueryHostToFile] Requerimiento enviado, esperando respuesta");
#endif
    /* Recibo la cabecera IPD o el close */
    while( (rc = WifiReadAt(cmd, WIFI_BUFFER_LEN, '\n', 250)) >= 0)
    {
        cmd[rc] = 0;
        if( !memcmp(cmd, "+IPD", 4))
        {
            if(str_section(cmd, ',', 2, str_tmp))
            {
                data_len = atoi(str_tmp);
            }
            if(strchr(cmd, ':'))
            {
                p = ((char*)(strchr(cmd, ':')+1));
                recv_len = strlen(p);
                /* La cabecera HTTP no va al archivo*/
                if(strstr(p, "200 OK"))
                {
                    http_200_ok = true;
                }
            }
        }
        else if( cmd[0] == '\r' && cmd[1] == '\n' && data_len )
        {
            recv_len += rc;
            /* La cabecera HTTP no va al archivo*/
            break;
        }
        else if(recv_len)
        {
            recv_len += rc;
            /* La cabecera HTTP no va al archivo*/
            /* Tomo datos de la cabecera HTTP */
            /* Parseo la cabacara http */
            if(HTTPGetHeadData(cmd, "Content-Length", str_tmp))
            {
#ifdef __DEBUG_WIFI__
                LogMessage("[WiFiQueryHostToFile] Content-Length [%s]", str_tmp);
#endif
                content_length = atol(str_tmp);
            }

            if(HTTPGetHeadData(cmd, "Content-Disposition", str_tmp))
            {
#ifdef __DEBUG_WIFI__
                LogMessage("[WiFiQueryHostToFile] Content-Disposition [%s]", str_tmp);
#endif
                if( !memcmp(str_tmp, "attachment;", 11) && strstr(str_tmp, "filename=") )
                {
                    p = (char*)(strstr(str_tmp, "filename=")+9);
                    q = &real_filename[0];
                    while(*p && ( (*p >= 0x30 && *p <= 0x39)||
                                  (*p >= 0x41 && *p <= 0x5A)||
                                  (*p >= 0x61 && *p <= 0x7A)||
                                  *p == 0x22 || *p == 0x2E||
                                  *p == 0x2D || *p == 0x5F||
                                  *p == 0x7E) )
                    {
                        if(*p != 0x22)
                        {
                            *q = *p;
                            q++;
                        }
                        p++;
                    }
                    *q = 0;
#ifdef __DEBUG_WIFI__
                    LogMessage("[WiFiQueryHostToFile] Archivo [%s]", real_filename);
#endif
                }
            }
        }
    }

    /* Se terminó de recibir la cabecera HTTP */
#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiQueryHostToFile] Fin cabecera. Recibiendo archivo de %i bytes", content_length);
#endif
    f = FSfopen(TMP_FILENAME, FS_WRITE);
    if( !f )
    {
        LogMessage("[WiFiQueryHostToFile] ERROR intentando abrir el archivo temporal [%s]", TMP_FILENAME);
        WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
        return (-1);
    }

    do
    {
        /* Recibo los datos */
        wait_to_read = 150;
        while(recv_len < data_len)
        {
            rc = WifiReadCount(cmd, ((data_len-recv_len)<WIFI_BUFFER_LEN)?(data_len-recv_len):WIFI_BUFFER_LEN, wait_to_read);
            wait_to_read = 50;
            if(rc < 0)
            {
                LogMessage("[WiFiQueryHostToFile] Time-Out faltando %i bytes", (data_len - recv_len));
                break;
            }
            cmd[rc] = 0;
            recv_len += rc;
            
#ifdef __DEBUG_WIFI__
            LogMessage("[WiFiQueryHostToFile] Recibidos %i bytes [%-40.40s]...", rc, cmd);
#endif
            /* Escribir cmd x rc bytes al archivo */
            FSfwrite(cmd, rc, 1, f);
            total_escrito += rc;
        }
        if(content_length > 0 && total_escrito >= content_length)
        {
            break;
        }
        
        rc = WifiReadCount(cmd, 16, wait_to_read);
        if(rc > 0)
        {
            cmd[rc] = 0;
#ifdef __DEBUG_WIFI__
            LogMessage("[WiFiQueryHostToFile] Recibidos %i bytes [%-40.40s]...", rc, cmd);
#endif
            p_ipd = strstr(cmd, "+IPD");
            if(p_ipd)
            {
                if(str_section(p_ipd, ',', 2, str_tmp))
                {
                    data_len = atoi(str_tmp);
                }
                if(strchr(p_ipd, ':'))
                {
                    p = ((char*)(strchr(p_ipd, ':')+1));
                    recv_len = rc - ((int)(p - &cmd[0]));

                    /* Escribir p x rc - ((int)(p - &cmd[0])) bytes al archivo */
                    FSfwrite(p, recv_len, 1, f);
                    total_escrito += recv_len;
                }                
            }
            else if( !memcmp(cmd, "0,CLOSED", 8))
            {
                closed = 1;
            }
            else if(content_length == total_escrito)
            {
                break;
            }
            else
            {
                LogMessage("[WiFiQueryHostToFile] ERROR esperando cabecera +IPD");
                break;
            }
        }
    } while (rc >= 0);

    if(real_filename[0] == 0)
    {
        strcpy(real_filename, filename);
    }
    
    LogMessage("[WiFiQueryHostToFile] Archivo [%s] Recibido %lu de %lu bytes",
                real_filename, total_escrito, content_length);
    
    if(http_200_ok && content_length == total_escrito)
    {
        FSremove(real_filename);
        FSrename(real_filename, f);
        FSfclose(f);
    }
    else
    {
        FSfclose(f);
    }
#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiQueryHostToFile] Esperando Cierre de conexion");
#endif

    if(closed == 0)
    {
        /* Me aseguro el Close */
        WiFiCommand("AT+CIPCLOSE=0", "OK", 10);
    }

    return recv_len;
}

void WiFiReadUnsolIPD(const char* msg)
{
    int rc;
    char str[256];
    char read_buffer[2048];
    unsigned int data_len = 0;
    char *p;

    char uri[256];
    char host[256];
    char request[8];
    unsigned int content_length = 0;

#ifdef __DEBUG_WIFI__
    LogMessage("[WiFiReadUnsolIPD] msg: [%s]", msg);
#endif

    strcpy(read_buffer, msg);
    rc = strlen(msg);
    
    p = NULL;
    strcpy(request, "NONE");
    do
    {
        read_buffer[rc] = 0;
        
        if( !memcmp(read_buffer, "+IPD", 4))
        {
            if(str_section(read_buffer, ',', 2, str))
            {
                data_len = atoi(str);
            }
            if(strchr(read_buffer, ':'))
            {
                p = ((char*)(strchr(read_buffer, ':')+1));
            }
            if(p)
            {
                /* De esta primera parte saco algunos datos */
                if( !memcmp(p, "GET ", 4))
                {
                    strcpy(request, "GET");
                }
                else if( !memcmp(p, "POST ", 5))
                {
                    strcpy(request, "POST");
                }
                HttpGetRequest(p, uri, 255);
            }
        }
        else if( read_buffer[0] == '\r' && read_buffer[1] == '\n' && data_len )
        {
            /* Fin de la cabecera */
            break;
        }
        else
        {
            /* La cabecera HTTP no va al archivo*/
            /* Tomo datos de la cabecera HTTP que necesito */
            if(HTTPGetHeadData(read_buffer, "Content-Length", str))
            {
                content_length = atol(str);
            }
            HTTPGetHeadData(read_buffer, "Host", host);

        }
    } while( (rc = WifiReadAt(read_buffer, 2047, '\n', 50)) > 0);
    /* se terminó de recibir la cabecera, falta recibir [content_length] bytes */
    /* Ya tengo request, uri, request, host y content_length */
    
    if(content_length > 2048)
    {
        WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
        LogMessage("[WiFiReadUnsolIPD] Por leer %u bytes, no hay espacio");
        return;
    }
    
    if(content_length > 0)
    {
        if( (rc = WifiReadCount(read_buffer, content_length, 500 )) <= 0)
        {
            WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
            LogMessage("[WiFiReadUnsolIPD] No se pudieron recibir los %u bytes restantes", content_length);
            return;
        }
        read_buffer[rc] = 0;
#ifdef __DEBUG_WIFI__
        LogMessage("[WiFiReadUnsolIPD] Recibido: %u Eperado: %i bytes", content_length, rc);
#endif
    }

    
    if(HttpProcessRequest(request, uri, host, content_length, read_buffer, 2048) > 0)
    {
        /* Send */
        sprintf(str, "AT+CIPSEND=0,%d", strlen(read_buffer));
        WifiWriteLine(str);
        /* Espero el prompt para enviar los datos */
        if(WifiReadAt(NULL, 9999, '>', 500) < 0)
        {
            LogMessage("[WiFiReadUnsolIPD] Time-Out esperando enviar datos");
            WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
            return;
        }
        if(WiFiCommand(read_buffer, "SEND OK", 1000) < 0)
        {
            LogMessage("[WiFiReadUnsolIPD] Time-Out esperando SEND OK");
            WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
            return;
        }
    }
    WiFiCommand("AT+CIPCLOSE=0", "OK", 100);
}

int WiFiScan( void)
{
    char cmd[128];

    g_wifi_select_ap_ssid[0] = 0;
    g_wifi_select_ap_mac[0] = 0;
    g_wifi_select_ap_signal_level = 0;
    
    if(g_wifi_config.u.config.wifi_ap1[0] == 0 && g_wifi_config.u.config.wifi_ap2[0] == 0)
    {
        LogMessage("[WiFiScan] No hay AP definido");
        return (-1);
    }

    if(g_wifi_config.u.config.wifi_ap1[0])
    {
        sprintf(cmd, "AT+CWLAP=\"%s\"", g_wifi_config.u.config.wifi_ap1);
        if(WiFiCommand(cmd, "OK", 500) < 0)
        {
            return (-1);
        }
    }
    
    if(g_wifi_config.u.config.wifi_ap2[0])
    {
        sprintf(cmd, "AT+CWLAP=\"%s\"", g_wifi_config.u.config.wifi_ap2);
        if(WiFiCommand(cmd, "OK", 500) < 0)
        {
            return (-1);
        }
    }
    
    LogMessage("[WiFiScan] Mejor señal: Lvl: %i Ssid: %s Mac: %s", 
            g_wifi_select_ap_signal_level, 
            g_wifi_select_ap_ssid, 
            g_wifi_select_ap_mac);

    return 0;
}

void WiFiGetSignalLevel()
{
    g_wifi_signal_level = 0;
    WiFiCommand("AT+CWJAP?", "OK", 150);
}

int WiFiSignalLevel()
{
    return g_wifi_signal_level;
}

unsigned int WiFiBadSignal()
{
    return g_contador_mala_senal;
}

unsigned int WiFiConnError()
{
    return g_contador_error_conexion;
}

unsigned int WiFiInitError()
{
    return g_contador_error_wifi_init;
}
