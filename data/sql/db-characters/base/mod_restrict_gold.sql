CREATE TABLE IF NOT EXISTS `mod_restrict_gold_treasury` (
    `id`      TINYINT UNSIGNED NOT NULL COMMENT 'Always 1: the realm has one treasury',
    `balance` BIGINT UNSIGNED  NOT NULL DEFAULT 0 COMMENT 'Copper held by the treasury',
    PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

INSERT IGNORE INTO `mod_restrict_gold_treasury` (`id`, `balance`) VALUES (1, 0);

CREATE TABLE IF NOT EXISTS `mod_restrict_gold_tax_log` (
    `id`               BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `time`             TIMESTAMP       NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `source`           VARCHAR(16)     NOT NULL COMMENT 'What was taxed, e.g. trade',
    `sender_guid`      INT UNSIGNED    NOT NULL COMMENT 'Character that gave the gold',
    `sender_account`   INT UNSIGNED    NOT NULL,
    `receiver_guid`    INT UNSIGNED    NOT NULL COMMENT 'Character that received the gold, less the tax',
    `receiver_account` INT UNSIGNED    NOT NULL,
    `amount`           INT UNSIGNED    NOT NULL COMMENT 'Copper sent, before tax',
    `tax`              INT UNSIGNED    NOT NULL COMMENT 'Copper withheld for the treasury',
    PRIMARY KEY (`id`),
    KEY `idx_time` (`time`),
    KEY `idx_sender` (`sender_guid`),
    KEY `idx_receiver` (`receiver_guid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
