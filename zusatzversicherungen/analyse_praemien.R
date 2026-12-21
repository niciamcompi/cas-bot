library(tidyverse)

# Pfade
pfad <- "zusatzversicherungen"
pfad_grafiken <- file.path(pfad, "grafiken")
dir.create(pfad_grafiken, showWarnings = FALSE)

# Daten einlesen und verknüpfen
produkte <- read_csv(file.path(pfad, "produkte.csv"), show_col_types = FALSE)

praemien_alle <- read_csv(
  file.path(pfad, "praemien.csv"),
  col_types = cols(praemie_monat_chf = col_double(), .default = col_guess())
) |>
  mutate(
    altersklasse = fct_inorder(altersklasse),
    kategorie = fct_inorder(kategorie),
    region = str_c(kanton, praemienregion, sep = "-")
  ) |>
  left_join(
    produkte |>
      select(kasse, produkt, zentrale_leistungen, kpt_referenzprodukt),
    by = c("kasse", "produkt")
  )

# Datenabdeckung: Anteil erfasster Prämien
abdeckung <- praemien_alle |>
  summarise(
    n_zeilen = n(),
    n_erfasst = sum(!is.na(praemie_monat_chf)),
    anteil_erfasst = n_erfasst / n_zeilen,
    .by = c(kasse, kategorie)
  ) |>
  arrange(kategorie, kasse)

print(abdeckung, n = Inf)

praemien <- praemien_alle |>
  filter(!is.na(praemie_monat_chf))

if (nrow(praemien) == 0) {
  stop("Noch keine Prämien erfasst: Spalte praemie_monat_chf ist leer.")
}

if (any(praemien$praemie_monat_chf < 0)) {
  stop("Negative Prämien gefunden, bitte Daten prüfen.")
}

# Kennzahlen je Kategorie
kennzahlen_kategorie <- praemien |>
  summarise(
    n = n(),
    mittelwert = mean(praemie_monat_chf),
    median = median(praemie_monat_chf),
    sd = sd(praemie_monat_chf),
    min = min(praemie_monat_chf),
    q25 = quantile(praemie_monat_chf, 0.25),
    q75 = quantile(praemie_monat_chf, 0.75),
    max = max(praemie_monat_chf),
    .by = kategorie
  ) |>
  arrange(kategorie)

print(kennzahlen_kategorie)

# Median je Kategorie und Altersklasse
median_alter <- praemien |>
  summarise(
    median = median(praemie_monat_chf),
    .by = c(kategorie, altersklasse)
  ) |>
  arrange(altersklasse) |>
  pivot_wider(names_from = altersklasse, values_from = median)

print(median_alter)

# Kassenvergleich: Median und Rang je Kategorie
vergleich_kassen <- praemien |>
  summarise(
    n = n(),
    median = median(praemie_monat_chf),
    min = min(praemie_monat_chf),
    max = max(praemie_monat_chf),
    .by = c(kategorie, kasse)
  ) |>
  mutate(rang = min_rank(median), .by = kategorie) |>
  arrange(kategorie, rang)

print(vergleich_kassen, n = Inf)

# Altersprogression: Faktor gegenüber Altersklasse 26-35
altersfaktor <- praemien |>
  summarise(
    median = median(praemie_monat_chf),
    .by = c(kategorie, kasse, altersklasse)
  ) |>
  mutate(
    faktor_zu_26_35 = median / median[altersklasse == "26-35"][1],
    .by = c(kategorie, kasse)
  ) |>
  arrange(kategorie, kasse, altersklasse)

print(altersfaktor, n = Inf)

# Regionale Streuung je Kategorie und Kasse
streuung_region <- praemien |>
  summarise(
    median = median(praemie_monat_chf),
    .by = c(kategorie, kasse, kanton, region)
  ) |>
  summarise(
    n_regionen = n(),
    guenstigste_region = region[which.min(median)],
    teuerste_region = region[which.max(median)],
    spanne_chf = max(median) - min(median),
    variationskoeffizient = sd(median) / mean(median),
    .by = c(kategorie, kasse)
  ) |>
  arrange(kategorie, desc(spanne_chf))

print(streuung_region, n = Inf)

# Vergleich mit dem zugeordneten KPT-Referenzprodukt (gleiche Region, Alter)
vergleich_kpt <- praemien |>
  filter(kasse != "KPT", !is.na(kpt_referenzprodukt)) |>
  inner_join(
    praemien |>
      filter(kasse == "KPT") |>
      select(
        kpt_referenzprodukt = produkt, kanton, praemienregion,
        altersklasse, geschlecht,
        praemie_kpt_chf = praemie_monat_chf
      ),
    by = c(
      "kpt_referenzprodukt", "kanton", "praemienregion", "altersklasse",
      "geschlecht"
    )
  ) |>
  mutate(
    differenz_chf = round(praemie_monat_chf - praemie_kpt_chf, 2),
    index_kpt = round(praemie_monat_chf / praemie_kpt_chf * 100, 1),
    guenstiger_als_kpt = differenz_chf < 0
  ) |>
  select(
    kategorie, kanton, praemienregion, region, altersklasse, geschlecht,
    kasse, produkt, praemie_monat_chf, kpt_referenzprodukt, praemie_kpt_chf,
    differenz_chf, index_kpt, guenstiger_als_kpt
  ) |>
  arrange(kategorie, region, altersklasse, index_kpt)

if (nrow(vergleich_kpt) == 0) {
  stop("Keine KPT-Prämien für einen Vergleich vorhanden.")
}

write_csv(vergleich_kpt, file.path(pfad, "vergleich_kpt.csv"), na = "")

# Zusammenfassung je Kasse und Kategorie (KPT = 100)
zusammenfassung_kpt <- vergleich_kpt |>
  summarise(
    n = n(),
    median_index = median(index_kpt),
    median_differenz_chf = median(differenz_chf),
    anteil_guenstiger = mean(guenstiger_als_kpt),
    .by = c(kategorie, kasse)
  ) |>
  arrange(kategorie, median_index)

print(zusammenfassung_kpt, n = Inf)

# Index gegenüber KPT nach Altersklasse
index_kpt_alter <- vergleich_kpt |>
  summarise(
    median_index = median(index_kpt),
    .by = c(kategorie, kasse, altersklasse)
  ) |>
  arrange(altersklasse) |>
  pivot_wider(names_from = altersklasse, values_from = median_index) |>
  arrange(kategorie, kasse)

print(index_kpt_alter, n = Inf)

# Grafik: Index gegenüber KPT
grafik_kpt <- vergleich_kpt |>
  ggplot(aes(x = fct_reorder(kasse, index_kpt), y = index_kpt)) +
  geom_hline(yintercept = 100, linetype = "dashed", colour = "grey40") +
  geom_boxplot(outlier.size = 0.5) +
  coord_flip() +
  facet_wrap(vars(kategorie)) +
  labs(
    title = "Prämien im Vergleich zu KPT (KPT = 100)",
    x = NULL,
    y = "Index (KPT = 100)"
  ) +
  theme_minimal()

# Grafik: Verteilung je Kasse und Kategorie
grafik_verteilung <- praemien |>
  ggplot(aes(
    x = fct_reorder(kasse, praemie_monat_chf),
    y = praemie_monat_chf
  )) +
  geom_boxplot(outlier.size = 0.5) +
  coord_flip() +
  facet_wrap(vars(kategorie), scales = "free_x") +
  labs(
    title = "Monatsprämien nach Kasse und Kategorie",
    x = NULL,
    y = "Prämie pro Monat (CHF)"
  ) +
  theme_minimal()

# Grafik: Median nach Altersklasse
grafik_alter <- praemien |>
  summarise(
    median = median(praemie_monat_chf),
    .by = c(kategorie, kasse, altersklasse)
  ) |>
  ggplot(aes(x = altersklasse, y = median, colour = kasse, group = kasse)) +
  geom_line() +
  geom_point(size = 1) +
  facet_wrap(vars(kategorie), scales = "free_y") +
  labs(
    title = "Median-Monatsprämie nach Altersklasse",
    x = "Altersklasse",
    y = "Prämie pro Monat (CHF)",
    colour = "Kasse"
  ) +
  theme_minimal() +
  theme(axis.text.x = element_text(angle = 45, hjust = 1))

# Grafik: Median nach Region und Kasse
grafik_region <- praemien |>
  summarise(
    median = median(praemie_monat_chf),
    .by = c(kategorie, kasse, region)
  ) |>
  ggplot(aes(x = kasse, y = fct_rev(region), fill = median)) +
  geom_tile() +
  facet_wrap(vars(kategorie)) +
  scale_fill_viridis_c(name = "CHF/Monat") +
  labs(title = "Median-Monatsprämie nach Prämienregion", x = NULL, y = NULL) +
  theme_minimal() +
  theme(axis.text.x = element_text(angle = 45, hjust = 1))

# Grafiken speichern
list(
  verteilung_kassen = grafik_verteilung,
  praemie_nach_alter = grafik_alter,
  praemie_nach_region = grafik_region,
  vergleich_kpt = grafik_kpt
) |>
  iwalk(
    \(grafik, name) ggsave(
      file.path(pfad_grafiken, str_c(name, ".png")),
      grafik,
      width = 11,
      height = 8,
      dpi = 150,
      bg = "white"
    )
  )
