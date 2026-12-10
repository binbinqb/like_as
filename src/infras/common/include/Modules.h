/**
 * @file    Modules.h
 * @brief   AUTOSAR BSW 模块 ID（DET 上报使用）
 *
 * @details 数值按 AUTOSAR 模块列表分配，**不要改**：DET 日志/台架按这些
 *          数值对账。项目未使用的模块 ID 保留，便于后续移植。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef MODULES_H
#define MODULES_H

#define MODULE_ID_CAN          ((uint16_t)80u)
#define MODULE_ID_CANIF        ((uint16_t)60u)
#define MODULE_ID_CANNM        ((uint16_t)31u)
#define MODULE_ID_CANSM        ((uint16_t)140u)
#define MODULE_ID_CANTRCV      ((uint16_t)70u)
#define MODULE_ID_CANTP        ((uint16_t)35u)
#define MODULE_ID_COM          ((uint16_t)50u)
#define MODULE_ID_COMM         ((uint16_t)12u)
#define MODULE_ID_DET          ((uint16_t)15u)
#define MODULE_ID_DCM          ((uint16_t)53u)
#define MODULE_ID_DEM          ((uint16_t)54u)
#define MODULE_ID_DOIP         ((uint16_t)173u)
#define MODULE_ID_DIO          ((uint16_t)120u)
#define MODULE_ID_PWM          ((uint16_t)121u)
#define MODULE_ID_ADC          ((uint16_t)123u)
#define MODULE_ID_ECUM         ((uint16_t)10u)
#define MODULE_ID_EA           ((uint16_t)40u)
#define MODULE_ID_EEP          ((uint16_t)90u)
#define MODULE_ID_FLS          ((uint16_t)92u)
#define MODULE_ID_FEE          ((uint16_t)21u)
#define MODULE_ID_LIN          ((uint16_t)82u)
#define MODULE_ID_LINIF        ((uint16_t)62u)
#define MODULE_ID_NM           ((uint16_t)29u)
#define MODULE_ID_NVM          ((uint16_t)20u)
#define MODULE_ID_PDUR         ((uint16_t)51u)
#define MODULE_ID_XCP          ((uint16_t)212u)
#define MODULE_ID_TCPIP        ((uint16_t)170u)
#define MODULE_ID_PORT         ((uint16_t)124u)
#define MODULE_ID_LINTP        ((uint16_t)1001u)
#define MODULE_ID_CSM          ((uint16_t)110u)
#define MODULE_ID_CRYPTO       ((uint16_t)114u)
#define MODULE_ID_SECOC        ((uint16_t)150u)
#define MODULE_ID_J1939TP      ((uint16_t)37u)
#define MODULE_ID_E2E          ((uint16_t)207u)
#define MODULE_ID_MIRROR       ((uint16_t)48u)
#define MODULE_ID_CANTSYN      ((uint16_t)161u)
#define MODULE_ID_SD           ((uint16_t)171u)
#define MODULE_ID_SOAD         ((uint16_t)56u)
#define MODULE_ID_SOMEIPTP     ((uint16_t)177u)
#define MODULE_ID_SOMEIPXF     ((uint16_t)174u)
#define MODULE_ID_UDPNM        ((uint16_t)33u)

#endif /* MODULES_H */
